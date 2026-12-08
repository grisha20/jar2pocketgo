#include "midp_m3g_imports.h"
#include "../gfx/midp_gfx.h"
#include "../core/midp_core.h"
#include "../platform/midp_platform.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern "C" MidpImage *midp_image_slot_mut(int32_t handle);

namespace {

constexpr int32_t Q16_ONE = 1 << 16;
constexpr int32_t RCP_LUT_SIZE = 512;
constexpr int32_t VCACHE_SIZE = 4096;

uint32_t g_rcp_q20[RCP_LUT_SIZE];
uint16_t g_inv_q15[256];
bool g_rcp_inited = false;

void ensure_rcp_lut() {
    if (g_rcp_inited) return;
    g_rcp_q20[0] = 0;
    for (int32_t i = 1; i < RCP_LUT_SIZE; i++) {
        g_rcp_q20[i] = (1u << 20) / static_cast<uint32_t>(i);
    }
    for (uint32_t i = 0; i < 256u; i++) {
        uint32_t denom = 32768u + (i << 7) + 64u;
        g_inv_q15[i] = static_cast<uint16_t>((1u << 30) / denom);
    }
    g_rcp_inited = true;
}

inline int64_t div_step64_q20(int64_t diff, int32_t denom, uint32_t inv20) {
    if (denom < RCP_LUT_SIZE) {
        if (diff > (1LL << 41) || diff < -(1LL << 41)) {
            return ((diff >> 10) * static_cast<int64_t>(inv20)) >> 10;
        }
        return (diff * static_cast<int64_t>(inv20)) >> 20;
    }
    return diff / denom;
}

/* Division-free perspective UV recovery from interpolated (uq, vq, q24) using CLZ + 1 Newton-Raphson step */
inline void eval_persp_uv(int64_t uq, int64_t vq, int32_t q24, int32_t &out_u, int32_t &out_v) {
    uint32_t q32 = (q24 > 1) ? static_cast<uint32_t>(q24) : 1u;
    int lz = __builtin_clz(q32);
    uint32_t qn = (lz >= 16) ? (q32 << (lz - 16)) : (q32 >> (16 - lz));
    uint32_t x0 = g_inv_q15[(qn - 32768u) >> 7];
    uint32_t two_m = (1u << 31) - qn * x0;
    int64_t inv_qn = static_cast<int64_t>((static_cast<uint64_t>(x0) * two_m) >> 30);
    int rsh = 30 - lz;
    if (rsh >= 0) {
        out_u = static_cast<int32_t>((uq * inv_qn) >> rsh);
        out_v = static_cast<int32_t>((vq * inv_qn) >> rsh);
    } else {
        out_u = static_cast<int32_t>((uq * inv_qn) << (-rsh));
        out_v = static_cast<int32_t>((vq * inv_qn) << (-rsh));
    }
}

inline int32_t mul_rcp20(int64_t diff, uint32_t inv20) {
    return static_cast<int32_t>((diff * static_cast<int64_t>(inv20)) >> 20);
}

/* Returns floor(2^(61 - lz) / d) (~30-bit accuracy via CLZ + LUT + 2 NR steps, zero division) */
static inline uint32_t rcp_q30(uint32_t d, int &out_lz) {
    int lz = __builtin_clz(d);
    out_lz = lz;
    uint32_t dn31 = d << lz;
    uint64_t x = static_cast<uint64_t>(g_inv_q15[(dn31 >> 23) - 256u]) << 15;
    uint64_t two_m = (2ULL << 30) - ((static_cast<uint64_t>(dn31) * x) >> 31);
    x = (x * two_m) >> 30;
    two_m = (2ULL << 30) - ((static_cast<uint64_t>(dn31) * x) >> 31);
    x = (x * two_m) >> 30;
    return static_cast<uint32_t>(x);
}

/* Computes (num << extra_sh) / d using inv_q30 = rcp_q30(d, lz) with zero 64-bit divisions. */
static inline int64_t mul_rcp_q30_sh_s64(int64_t num, int extra_sh, uint32_t inv_q30, int lz) {
    bool neg = (num < 0);
    uint64_t u = neg ? static_cast<uint64_t>(-num) : static_cast<uint64_t>(num);
    int rsh = 61 - lz - extra_sh;
    uint64_t q;
    if (u < (1ULL << 33)) {
        q = (u * inv_q30) >> rsh;
    } else {
        uint64_t hi = u >> 32;
        uint64_t lo = u & 0xFFFFFFFFULL;
        uint64_t inv = inv_q30;
        int rsh_hi = rsh - 32;
        uint64_t term_hi = (rsh_hi >= 0) ? ((hi * inv) >> rsh_hi) : ((hi * inv) << (-rsh_hi));
        q = term_hi + ((lo * inv) >> rsh);
    }
    return neg ? -static_cast<int64_t>(q) : static_cast<int64_t>(q);
}

struct Vec4 {
    int64_t x, y, z, w;
};

struct ClipVert {
    Vec4 c;
    int32_t u_q16;
    int32_t v_q16;
    uint8_t r, g, b;
};

struct ScreenVert {
    int64_t w;          /* positive clip-space W (>= w_near) */
    int64_t uq, vq;     /* perspective-weighted U*q>>8, V*q>>8 (filled per triangle) */
    int32_t q24;        /* normalized 1/W in Q24 (256..16777216) */
    int32_t sx_q4, sy_q4; /* Q28.4 subpixel screen coords (16 units = 1 px) */
    int32_t z16;        /* clamped 16..65519 depth */
    int32_t u_q16;
    int32_t v_q16;
    uint8_t r, g, b;
    uint8_t clipped;
    uint8_t outcode;
};

struct EdgeDDA {
    int64_t uq, duq;
    int64_t vq, dvq;
    int32_t q24, dq24;
    int64_t x, dx;      /* Q47.16 */
    int32_t z, dz;      /* Q16.8 */
    int32_t u, du;      /* Q16.16 */
    int32_t v, dv;      /* Q16.16 */
    int32_t r, dr;      /* Q8.16 */
    int32_t g, dg;      /* Q8.16 */
    int32_t b, db;      /* Q8.16 */
};

struct Context3D {
    int32_t target_handle = 0;
    int32_t vp_x = 0, vp_y = 0, vp_w = 240, vp_h = 320;
    int32_t proj[16] = {};
    int32_t view[16] = {};
    uint32_t ambient_rgb = 0x404040u;
    uint32_t dir_rgb = 0xFFFFFFu;
    int32_t light_dx = 0, light_dy = Q16_ONE, light_dz = 0;
    bool lighting_enabled = false;
    uint16_t *zbuf = nullptr;
    int32_t zbuf_w = 0, zbuf_h = 0;
};

Context3D g_ctx;
ScreenVert g_vcache[VCACHE_SIZE];
uint32_t g_vcache_stamp[VCACHE_SIZE];
uint32_t g_vcache_gen = 0;

void ensure_zbuf(int32_t w, int32_t h) {
    if (w <= 0 || h <= 0) return;
    if (g_ctx.zbuf && g_ctx.zbuf_w == w && g_ctx.zbuf_h == h) return;
    free(g_ctx.zbuf);
    g_ctx.zbuf = static_cast<uint16_t *>(malloc(static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(uint16_t)));
    g_ctx.zbuf_w = w;
    g_ctx.zbuf_h = h;
    if (g_ctx.zbuf) {
        memset(g_ctx.zbuf, 0xFF, static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(uint16_t));
    }
}

void mat4_mul(const int32_t *a, const int32_t *b, int32_t *out) {
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            int64_t acc = 0;
            for (int k = 0; k < 4; k++) {
                acc += static_cast<int64_t>(a[k * 4 + r]) * b[c * 4 + k];
            }
            out[c * 4 + r] = static_cast<int32_t>(acc >> 16);
        }
    }
}

inline Vec4 mat4_xform(const int32_t *m, int32_t x, int32_t y, int32_t z) {
    Vec4 v;
    v.x = ((static_cast<int64_t>(m[0]) * x + static_cast<int64_t>(m[4]) * y + static_cast<int64_t>(m[8]) * z) >> 16) + static_cast<int64_t>(m[12]);
    v.y = ((static_cast<int64_t>(m[1]) * x + static_cast<int64_t>(m[5]) * y + static_cast<int64_t>(m[9]) * z) >> 16) + static_cast<int64_t>(m[13]);
    v.z = ((static_cast<int64_t>(m[2]) * x + static_cast<int64_t>(m[6]) * y + static_cast<int64_t>(m[10]) * z) >> 16) + static_cast<int64_t>(m[14]);
    v.w = ((static_cast<int64_t>(m[3]) * x + static_cast<int64_t>(m[7]) * y + static_cast<int64_t>(m[11]) * z) >> 16) + static_cast<int64_t>(m[15]);
    return v;
}

inline uint16_t pack_565(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

inline uint16_t blend_rgb565_a8(uint16_t fg, uint16_t bg, uint8_t a) {
    uint32_t a5 = (static_cast<uint32_t>(a) + 4u) >> 3;
    if (a5 == 0u) return bg;
    if (a5 >= 32u) return fg;
    uint32_t inv5 = 32u - a5;
    uint32_t f_grb = (static_cast<uint32_t>(fg) | (static_cast<uint32_t>(fg) << 16)) & 0x07E0F81Fu;
    uint32_t b_grb = (static_cast<uint32_t>(bg) | (static_cast<uint32_t>(bg) << 16)) & 0x07E0F81Fu;
    uint32_t res = ((f_grb * a5 + b_grb * inv5) >> 5) & 0x07E0F81Fu;
    return static_cast<uint16_t>(res | (res >> 16));
}

inline uint16_t scale_rgb565_a8(uint16_t c, uint8_t a) {
    uint32_t a5 = (static_cast<uint32_t>(a) + 4u) >> 3;
    if (a5 == 0u) return 0u;
    if (a5 >= 32u) return c;
    uint32_t grb = (static_cast<uint32_t>(c) | (static_cast<uint32_t>(c) << 16)) & 0x07E0F81Fu;
    uint32_t res = ((grb * a5) >> 5) & 0x07E0F81Fu;
    return static_cast<uint16_t>(res | (res >> 16));
}

static inline uint16_t add_sat_565(uint16_t bg, uint16_t fg) {
    uint32_t r = (bg & 0xF800u) + (fg & 0xF800u);
    if (r > 0xF800u) r = 0xF800u;
    uint32_t g = (bg & 0x07E0u) + (fg & 0x07E0u);
    if (g > 0x07E0u) g = 0x07E0u;
    uint32_t b = (bg & 0x001Fu) + (fg & 0x001Fu);
    if (b > 0x001Fu) b = 0x001Fu;
    return static_cast<uint16_t>(r | g | b);
}

static inline void fill_span_565(uint16_t *dst, int32_t count, uint16_t c565) {
    if (count <= 0) return;
    if (reinterpret_cast<uintptr_t>(dst) & 2u) {
        *dst++ = c565;
        count--;
    }
    uint32_t c32 = static_cast<uint32_t>(c565) | (static_cast<uint32_t>(c565) << 16);
    uint32_t *p32 = reinterpret_cast<uint32_t *>(dst);
    while (count >= 2) {
        *p32++ = c32;
        count -= 2;
    }
    if (count > 0) {
        *reinterpret_cast<uint16_t *>(p32) = c565;
    }
}

inline int32_t ceil_pixel_center_q4(int32_t v_q4) {
    int32_t s = v_q4 + 7;
    return (s >= 0) ? (s >> 4) : -(((-s) + 15) >> 4);
}

inline int32_t ceil_pixel_center_q16(int64_t x_q16) {
    int64_t s = x_q16 + 32767LL;
    return static_cast<int32_t>((s >= 0) ? (s >> 16) : -(((-s) + 65535LL) >> 16));
}

inline void edge_init(EdgeDDA &e, const ScreenVert &a, const ScreenVert &b,
                      int32_t dy_q4, int32_t y_first, bool has_tex, bool persp, bool need_rgb) {
    uint32_t inv = 0u;
    uint32_t inv_q30 = 0u;
    int inv_lz = 0;
    const bool small = (dy_q4 < RCP_LUT_SIZE);
    if (small) {
        inv = g_rcp_q20[dy_q4];
        e.dx = (static_cast<int64_t>(b.sx_q4 - a.sx_q4) * static_cast<int64_t>(inv)) >> 4;
        e.dz = static_cast<int32_t>((static_cast<int64_t>(b.z16 - a.z16) * static_cast<int64_t>(inv)) >> 8);
    } else {
        inv_q30 = rcp_q30(static_cast<uint32_t>(dy_q4), inv_lz);
        e.dx = mul_rcp_q30_sh_s64(static_cast<int64_t>(b.sx_q4 - a.sx_q4), 16, inv_q30, inv_lz);
        e.dz = static_cast<int32_t>(mul_rcp_q30_sh_s64(static_cast<int64_t>(b.z16 - a.z16), 12, inv_q30, inv_lz));
    }
    int64_t pre_q4 = (static_cast<int64_t>(y_first) << 4) + 8LL - static_cast<int64_t>(a.sy_q4);
    e.x = (static_cast<int64_t>(a.sx_q4) << 12) + ((e.dx * pre_q4) >> 4);
    e.z = (a.z16 << 8) + static_cast<int32_t>((static_cast<int64_t>(e.dz) * pre_q4) >> 4);
    if (persp) {
        if (small) {
            e.duq = div_step64_q20((b.uq - a.uq) << 4, dy_q4, inv);
            e.dvq = div_step64_q20((b.vq - a.vq) << 4, dy_q4, inv);
            e.dq24 = mul_rcp20((static_cast<int64_t>(b.q24) - static_cast<int64_t>(a.q24)) << 4, inv);
        } else {
            e.duq = mul_rcp_q30_sh_s64(b.uq - a.uq, 4, inv_q30, inv_lz);
            e.dvq = mul_rcp_q30_sh_s64(b.vq - a.vq, 4, inv_q30, inv_lz);
            e.dq24 = static_cast<int32_t>(mul_rcp_q30_sh_s64(static_cast<int64_t>(b.q24) - static_cast<int64_t>(a.q24), 4, inv_q30, inv_lz));
        }
        e.uq = a.uq + ((e.duq * pre_q4) >> 4);
        e.vq = a.vq + ((e.dvq * pre_q4) >> 4);
        e.q24 = a.q24 + static_cast<int32_t>((static_cast<int64_t>(e.dq24) * pre_q4) >> 4);
        e.u = e.v = e.du = e.dv = 0;
    } else if (has_tex) {
        if (small) {
            e.du = mul_rcp20((static_cast<int64_t>(b.u_q16) - static_cast<int64_t>(a.u_q16)) << 4, inv);
            e.dv = mul_rcp20((static_cast<int64_t>(b.v_q16) - static_cast<int64_t>(a.v_q16)) << 4, inv);
        } else {
            e.du = static_cast<int32_t>(mul_rcp_q30_sh_s64(static_cast<int64_t>(b.u_q16) - static_cast<int64_t>(a.u_q16), 4, inv_q30, inv_lz));
            e.dv = static_cast<int32_t>(mul_rcp_q30_sh_s64(static_cast<int64_t>(b.v_q16) - static_cast<int64_t>(a.v_q16), 4, inv_q30, inv_lz));
        }
        e.u = a.u_q16 + static_cast<int32_t>((static_cast<int64_t>(e.du) * pre_q4) >> 4);
        e.v = a.v_q16 + static_cast<int32_t>((static_cast<int64_t>(e.dv) * pre_q4) >> 4);
        e.uq = e.vq = e.duq = e.dvq = 0;
        e.q24 = e.dq24 = 0;
    } else {
        e.u = e.v = e.du = e.dv = 0;
        e.uq = e.vq = e.duq = e.dvq = 0;
        e.q24 = e.dq24 = 0;
    }
    if (need_rgb) {
        if (small) {
            e.dr = static_cast<int32_t>(static_cast<int64_t>(static_cast<int32_t>(b.r) - a.r) * static_cast<int64_t>(inv));
            e.dg = static_cast<int32_t>(static_cast<int64_t>(static_cast<int32_t>(b.g) - a.g) * static_cast<int64_t>(inv));
            e.db = static_cast<int32_t>(static_cast<int64_t>(static_cast<int32_t>(b.b) - a.b) * static_cast<int64_t>(inv));
        } else {
            e.dr = static_cast<int32_t>(mul_rcp_q30_sh_s64(static_cast<int64_t>(static_cast<int32_t>(b.r) - a.r), 20, inv_q30, inv_lz));
            e.dg = static_cast<int32_t>(mul_rcp_q30_sh_s64(static_cast<int64_t>(static_cast<int32_t>(b.g) - a.g), 20, inv_q30, inv_lz));
            e.db = static_cast<int32_t>(mul_rcp_q30_sh_s64(static_cast<int64_t>(static_cast<int32_t>(b.b) - a.b), 20, inv_q30, inv_lz));
        }
        e.r = (static_cast<int32_t>(a.r) << 16) + static_cast<int32_t>((static_cast<int64_t>(e.dr) * pre_q4) >> 4);
        e.g = (static_cast<int32_t>(a.g) << 16) + static_cast<int32_t>((static_cast<int64_t>(e.dg) * pre_q4) >> 4);
        e.b = (static_cast<int32_t>(a.b) << 16) + static_cast<int32_t>((static_cast<int64_t>(e.db) * pre_q4) >> 4);
    } else {
        e.r = e.g = e.b = 255 << 16;
        e.dr = e.dg = e.db = 0;
    }
}

inline void edge_advance(EdgeDDA &e, int32_t steps, bool has_tex, bool persp, bool need_rgb) {
    if (steps <= 0) return;
    e.x += e.dx * steps;
    e.z += e.dz * steps;
    if (persp) {
        e.uq += e.duq * steps;
        e.vq += e.dvq * steps;
        e.q24 += e.dq24 * steps;
    } else if (has_tex) {
        e.u += e.du * steps;
        e.v += e.dv * steps;
    }
    if (need_rgb) {
        e.r += e.dr * steps;
        e.g += e.dg * steps;
        e.b += e.db * steps;
    }
}

inline void edge_step(EdgeDDA &e, bool has_tex, bool persp, bool need_rgb) {
    e.x += e.dx;
    e.z += e.dz;
    if (persp) {
        e.uq += e.duq;
        e.vq += e.dvq;
        e.q24 += e.dq24;
    } else if (has_tex) {
        e.u += e.du;
        e.v += e.dv;
    }
    if (need_rgb) {
        e.r += e.dr;
        e.g += e.dg;
        e.b += e.db;
    }
}

struct RasterParams;

struct ChunkUVZ {
    int32_t count;
    int32_t z, dz;
    int32_t u, du;
    int32_t v, dv;
};

struct ChunkRGB {
    int32_t r, dr;
    int32_t g, dg;
    int32_t b, db;
    bool flat_rgb;
    bool gray_rgb;
};

using ChunkFn = void (*)(const RasterParams &rp, uint16_t *fp, uint16_t *zp, const ChunkUVZ &st);

struct RasterParams {
    MidpImage *dst;
    uint16_t *zbuf;
    int32_t zbuf_w;
    int32_t zbuf_h;
    int32_t cx0;
    int32_t cx1;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
    const MidpTexMip *mip;
    ChunkFn chunk_fn;
    int32_t tex_w;
    int32_t tex_h;
    uint32_t w_mask;
    uint32_t h_mask;
    int32_t w_shift;
    int32_t blend_mode;
    bool has_tex;
    bool tex_pot;
    bool need_rgb;
    bool z_test;
    bool z_write;
    bool clamp_s;
    bool clamp_t;
    bool use_colorkey;
    uint8_t mip_max;
    int32_t fast_path; /* 0=general, 1..7=PoT repeat, 8..9=PoT clamp ZRW, 10=PoT ADD, 11=PoT clamp alpha ZRO */
};

static inline void ensure_tex_mip(MidpImage *tex) {
    if (!tex || tex->is_mutable || tex->tex_mip != nullptr) return;
    if (!tex->rgb565 || tex->width <= 0 || tex->height <= 0) return;
    if ((tex->width & (tex->width - 1)) != 0 || (tex->height & (tex->height - 1)) != 0) return;

    MidpTexMip *m = static_cast<MidpTexMip *>(calloc(1, sizeof(MidpTexMip)));
    if (!m) return;

    if (tex->alpha && tex->alpha_mode == MIDP_ALPHA_BITMASK_1BIT) {
        size_t npx = static_cast<size_t>(tex->width) * static_cast<size_t>(tex->height);
        uint16_t *px = tex->rgb565;
        const uint8_t *al = tex->alpha;
        for (size_t i = 0; i < npx; i++) {
            if (al[i] < 128u) {
                px[i] = 0xF81Fu;
            } else if (px[i] == 0xF81Fu) {
                px[i] = 0xF81Eu;
            }
        }
        m->has_colorkey = 1u;
    }

    if (tex->width >= 128 && tex->height >= 128) {
        const uint16_t *src_px = tex->rgb565;
        const uint8_t *src_a = tex->alpha;
        int32_t sw = tex->width;
        int32_t sh = tex->height;
        bool need_alpha = (src_a != nullptr && !m->has_colorkey);

        for (int k = 0; k < 3; k++) {
            int32_t dw = sw >> 1;
            int32_t dh = sh >> 1;
            if (dw < 64 || dh < 64) break;
            size_t dsz = static_cast<size_t>(dw) * static_cast<size_t>(dh);
            uint16_t *dst_px = static_cast<uint16_t *>(malloc(dsz * sizeof(uint16_t)));
            uint8_t *dst_a = need_alpha ? static_cast<uint8_t *>(malloc(dsz)) : nullptr;
            if (!dst_px || (need_alpha && !dst_a)) {
                free(dst_px);
                free(dst_a);
                break;
            }

            for (int32_t y = 0; y < dh; y++) {
                const uint16_t *r0 = src_px + static_cast<size_t>(y * 2) * static_cast<size_t>(sw);
                const uint16_t *r1 = r0 + sw;
                uint16_t *dp = dst_px + static_cast<size_t>(y) * static_cast<size_t>(dw);
                if (!src_a) {
                    for (int32_t x = 0; x < dw; x++) {
                        uint16_t c0 = r0[x * 2], c1 = r0[x * 2 + 1];
                        uint16_t c2 = r1[x * 2], c3 = r1[x * 2 + 1];
                        uint32_t rb = ((c0 & 0xF81Fu) + (c1 & 0xF81Fu) + (c2 & 0xF81Fu) + (c3 & 0xF81Fu) + 0x0802u) >> 2;
                        uint32_t g = ((c0 & 0x07E0u) + (c1 & 0x07E0u) + (c2 & 0x07E0u) + (c3 & 0x07E0u) + 0x0040u) >> 2;
                        dp[x] = static_cast<uint16_t>((rb & 0xF81Fu) | (g & 0x07E0u));
                    }
                } else if (m->has_colorkey) {
                    for (int32_t x = 0; x < dw; x++) {
                        uint16_t p[4] = { r0[x * 2], r0[x * 2 + 1], r1[x * 2], r1[x * 2 + 1] };
                        uint32_t r = 0u, g = 0u, b = 0u, oc = 0u;
                        for (int j = 0; j < 4; j++) {
                            if (p[j] != 0xF81Fu) {
                                r += (p[j] >> 11) & 0x1Fu;
                                g += (p[j] >> 5) & 0x3Fu;
                                b += p[j] & 0x1Fu;
                                oc++;
                            }
                        }
                        if (oc < 2u) {
                            dp[x] = 0xF81Fu;
                        } else {
                            if (oc == 4u) { r = (r + 2u) >> 2; g = (g + 2u) >> 2; b = (b + 2u) >> 2; }
                            else if (oc == 2u) { r = (r + 1u) >> 1; g = (g + 1u) >> 1; b = (b + 1u) >> 1; }
                            else { r = (r * 21846u + 32768u) >> 16; g = (g * 21846u + 32768u) >> 16; b = (b * 21846u + 32768u) >> 16; }
                            uint16_t out = static_cast<uint16_t>((r << 11) | (g << 5) | b);
                            dp[x] = (out == 0xF81Fu) ? 0xF81Eu : out;
                        }
                    }
                } else {
                    const uint8_t *a0 = src_a + static_cast<size_t>(y * 2) * static_cast<size_t>(sw);
                    const uint8_t *a1 = a0 + sw;
                    uint8_t *da = dst_a + static_cast<size_t>(y) * static_cast<size_t>(dw);
                    for (int32_t x = 0; x < dw; x++) {
                        uint16_t p[4] = { r0[x * 2], r0[x * 2 + 1], r1[x * 2], r1[x * 2 + 1] };
                        uint8_t av[4] = { a0[x * 2], a0[x * 2 + 1], a1[x * 2], a1[x * 2 + 1] };
                        uint32_t asum = static_cast<uint32_t>(av[0]) + av[1] + av[2] + av[3];
                        da[x] = static_cast<uint8_t>((asum + 2u) >> 2);
                        uint32_t r = 0u, g = 0u, b = 0u, vc = 0u;
                        for (int j = 0; j < 4; j++) {
                            if (av[j] > 0u) {
                                r += (p[j] >> 11) & 0x1Fu;
                                g += (p[j] >> 5) & 0x3Fu;
                                b += p[j] & 0x1Fu;
                                vc++;
                            }
                        }
                        if (vc == 0u) {
                            dp[x] = 0u;
                        } else {
                            if (vc == 4u) { r = (r + 2u) >> 2; g = (g + 2u) >> 2; b = (b + 2u) >> 2; }
                            else if (vc == 2u) { r = (r + 1u) >> 1; g = (g + 1u) >> 1; b = (b + 1u) >> 1; }
                            else if (vc == 3u) { r = (r * 21846u + 32768u) >> 16; g = (g * 21846u + 32768u) >> 16; b = (b * 21846u + 32768u) >> 16; }
                            dp[x] = static_cast<uint16_t>((r << 11) | (g << 5) | b);
                        }
                    }
                }
            }
            m->rgb565[k] = dst_px;
            m->alpha[k] = dst_a;
            m->w[k] = dw;
            m->h[k] = dh;
            m->max_level = static_cast<uint8_t>(k + 1);
            src_px = dst_px;
            src_a = dst_a;
            sw = dw;
            sh = dh;
        }
    }

    tex->tex_mip = m;
}

static inline uint16_t swar_modulate_565(uint16_t tc, uint32_t scale5) {
    uint32_t grb = (static_cast<uint32_t>(tc) | (static_cast<uint32_t>(tc) << 16)) & 0x07E0F81Fu;
    uint32_t res = ((grb * scale5) >> 5) & 0x07E0F81Fu;
    return static_cast<uint16_t>(res | (res >> 16));
}

static inline void draw_pot_opaque_zrw(
    const uint16_t *tex_px, uint32_t w_mask, uint32_t v_rshift, uint32_t h_mask_sh,
    uint16_t *fp, uint16_t *zp, int32_t count,
    int32_t cur_z, int32_t dz, int32_t cur_u, int32_t du, int32_t cur_v, int32_t dv) {
    if (cur_z < 0) cur_z = 0;
    if (((reinterpret_cast<uintptr_t>(fp) ^ reinterpret_cast<uintptr_t>(zp)) & 2u) == 0u) {
        if (count > 0 && (reinterpret_cast<uintptr_t>(fp) & 2u)) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                              (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                *fp = tex_px[ti];
                *zp = zval;
            }
            fp++; zp++;
            cur_z += dz; cur_u += du; cur_v += dv;
            count--;
        }
        while (count >= 2) {
            uint32_t zpair = *reinterpret_cast<const uint32_t *>(zp);
            int32_t next_z = cur_z + dz;
            uint16_t z0 = static_cast<uint16_t>(cur_z >> 8);
            uint16_t z1 = static_cast<uint16_t>(next_z >> 8);
            uint32_t zb0 = zpair & 0xFFFFu;
            uint32_t zb1 = zpair >> 16;
            uint32_t u1 = static_cast<uint32_t>(cur_u + du);
            uint32_t v1 = static_cast<uint32_t>(cur_v + dv);
            if (z0 <= zb0) {
                uint32_t ti0 = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                               (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                uint16_t c0 = tex_px[ti0];
                if (z1 <= zb1) {
                    uint32_t ti1 = ((v1 >> v_rshift) & h_mask_sh) | ((u1 >> 16) & w_mask);
                    uint32_t c1 = tex_px[ti1];
                    *reinterpret_cast<uint32_t *>(fp) = static_cast<uint32_t>(c0) | (c1 << 16);
                    *reinterpret_cast<uint32_t *>(zp) = static_cast<uint32_t>(z0) | (static_cast<uint32_t>(z1) << 16);
                } else {
                    fp[0] = c0;
                    zp[0] = z0;
                }
            } else if (z1 <= zb1) {
                uint32_t ti1 = ((v1 >> v_rshift) & h_mask_sh) | ((u1 >> 16) & w_mask);
                fp[1] = tex_px[ti1];
                zp[1] = z1;
            }
            fp += 2; zp += 2;
            cur_z = next_z + dz;
            cur_u = static_cast<int32_t>(u1) + du;
            cur_v = static_cast<int32_t>(v1) + dv;
            count -= 2;
        }
    }
    while (count--) {
        uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
        if (zval <= *zp) {
            uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                          (static_cast<uint32_t>(cur_u >> 16) & w_mask);
            *fp = tex_px[ti];
            *zp = zval;
        }
        fp++; zp++;
        cur_z += dz; cur_u += du; cur_v += dv;
    }
}

inline void resolve_mip(
    const RasterParams &rp,
    int32_t &u, int32_t &du, int32_t &v, int32_t &dv,
    const uint16_t *&tex_px, const uint8_t *&tex_alpha,
    uint32_t &w_mask, uint32_t &h_mask, int32_t &w_shift) {
    tex_px = rp.tex_px;
    tex_alpha = rp.tex_alpha;
    w_mask = rp.w_mask;
    h_mask = rp.h_mask;
    w_shift = rp.w_shift;
    if (rp.mip_max > 0u && rp.mip != nullptr) {
        int32_t adu = (du >= 0) ? du : -du;
        int32_t adv = (dv >= 0) ? dv : -dv;
        uint32_t step_i = static_cast<uint32_t>(adu > adv ? adu : adv) >> 16;
        int lvl = (step_i >= 6u) ? 3 : ((step_i >= 3u) ? 2 : ((step_i >= 2u) ? 1 : 0));
        if (lvl > static_cast<int>(rp.mip_max)) lvl = static_cast<int>(rp.mip_max);
        if (lvl > 0) {
            const MidpTexMip *m = rp.mip;
            if (m->rgb565[lvl - 1] != nullptr &&
                (!tex_alpha || (rp.use_colorkey && !rp.need_rgb) || m->alpha[lvl - 1] != nullptr)) {
                tex_px = m->rgb565[lvl - 1];
                tex_alpha = m->alpha[lvl - 1];
                w_mask = static_cast<uint32_t>(m->w[lvl - 1] - 1);
                h_mask = static_cast<uint32_t>(m->h[lvl - 1] - 1);
                w_shift -= lvl;
                u >>= lvl; du >>= lvl;
                v >>= lvl; dv >>= lvl;
            }
        }
    }
}

__attribute__((noinline))
void chunk_fp1_opaque_zrw(const RasterParams &rp, uint16_t *fp, uint16_t *zp, const ChunkUVZ &st) {
    if (!zp || st.count <= 0) return;
    int32_t cur_u = st.u, du = st.du, cur_v = st.v, dv = st.dv;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
    uint32_t w_mask, h_mask;
    int32_t w_shift;
    resolve_mip(rp, cur_u, du, cur_v, dv, tex_px, tex_alpha, w_mask, h_mask, w_shift);
    const uint32_t v_rshift = static_cast<uint32_t>(16 - w_shift);
    const uint32_t h_mask_sh = h_mask << w_shift;
    draw_pot_opaque_zrw(tex_px, w_mask, v_rshift, h_mask_sh,
                        fp, zp, st.count, st.z, st.dz, cur_u, du, cur_v, dv);
}

__attribute__((noinline))
void chunk_fp3_opaque_noz(const RasterParams &rp, uint16_t *fp, uint16_t *zp, const ChunkUVZ &st) {
    (void)zp;
    int32_t count = st.count;
    if (count <= 0) return;
    int32_t cur_u = st.u, du = st.du, cur_v = st.v, dv = st.dv;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
    uint32_t w_mask, h_mask;
    int32_t w_shift;
    resolve_mip(rp, cur_u, du, cur_v, dv, tex_px, tex_alpha, w_mask, h_mask, w_shift);
    const uint32_t v_rshift = static_cast<uint32_t>(16 - w_shift);
    const uint32_t h_mask_sh = h_mask << w_shift;

    uint16_t *p = fp;
    if (count > 0 && (reinterpret_cast<uintptr_t>(p) & 2u)) {
        uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                      (static_cast<uint32_t>(cur_u >> 16) & w_mask);
        *p++ = tex_px[ti];
        cur_u += du; cur_v += dv;
        count--;
    }
    uint32_t *p32 = reinterpret_cast<uint32_t *>(p);
    while (count >= 2) {
        uint32_t ti0 = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                       (static_cast<uint32_t>(cur_u >> 16) & w_mask);
        uint32_t u1 = static_cast<uint32_t>(cur_u + du);
        uint32_t v1 = static_cast<uint32_t>(cur_v + dv);
        uint32_t c0 = tex_px[ti0];
        uint32_t ti1 = ((v1 >> v_rshift) & h_mask_sh) | ((u1 >> 16) & w_mask);
        uint32_t c1 = tex_px[ti1];
        *p32++ = c0 | (c1 << 16);
        cur_u = static_cast<int32_t>(u1) + du;
        cur_v = static_cast<int32_t>(v1) + dv;
        count -= 2;
    }
    if (count > 0) {
        uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                      (static_cast<uint32_t>(cur_u >> 16) & w_mask);
        *reinterpret_cast<uint16_t *>(p32) = tex_px[ti];
    }
}

__attribute__((noinline))
void chunk_fp2_cutout_zrw(const RasterParams &rp, uint16_t *fp, uint16_t *zp, const ChunkUVZ &st) {
    int32_t count = st.count;
    if (!zp || count <= 0) return;
    int32_t cur_z = st.z, dz = st.dz, cur_u = st.u, du = st.du, cur_v = st.v, dv = st.dv;
    if (cur_z < 0) cur_z = 0;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
    uint32_t w_mask, h_mask;
    int32_t w_shift;
    resolve_mip(rp, cur_u, du, cur_v, dv, tex_px, tex_alpha, w_mask, h_mask, w_shift);
    const uint32_t v_rshift = static_cast<uint32_t>(16 - w_shift);
    const uint32_t h_mask_sh = h_mask << w_shift;

    if (rp.use_colorkey) {
        if ((reinterpret_cast<uintptr_t>(zp) & 2u) && count > 0) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                              (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                uint16_t c = tex_px[ti];
                if (c != 0xF81Fu) { *fp = c; *zp = zval; }
            }
            fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv; count--;
        }
        if ((reinterpret_cast<uintptr_t>(zp) & 2u) == 0u) {
            while (count >= 2) {
                uint32_t zpair = *reinterpret_cast<const uint32_t *>(zp);
                int32_t next_z = cur_z + dz;
                uint16_t z0 = static_cast<uint16_t>(cur_z >> 8);
                uint16_t z1 = static_cast<uint16_t>(next_z >> 8);
                uint32_t u1 = static_cast<uint32_t>(cur_u + du);
                uint32_t v1 = static_cast<uint32_t>(cur_v + dv);
                if (z0 <= (zpair & 0xFFFFu)) {
                    uint32_t ti0 = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                   (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                    uint16_t c0 = tex_px[ti0];
                    if (c0 != 0xF81Fu) { fp[0] = c0; zp[0] = z0; }
                }
                if (z1 <= (zpair >> 16)) {
                    uint32_t ti1 = ((v1 >> v_rshift) & h_mask_sh) | ((u1 >> 16) & w_mask);
                    uint16_t c1 = tex_px[ti1];
                    if (c1 != 0xF81Fu) { fp[1] = c1; zp[1] = z1; }
                }
                fp += 2; zp += 2;
                cur_z = next_z + dz; cur_u = static_cast<int32_t>(u1) + du; cur_v = static_cast<int32_t>(v1) + dv;
                count -= 2;
            }
        }
        while (count--) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                              (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                uint16_t c = tex_px[ti];
                if (c != 0xF81Fu) { *fp = c; *zp = zval; }
            }
            fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
        }
        return;
    }
    while (count--) {
        uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
        if (zval <= *zp) {
            uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                          (static_cast<uint32_t>(cur_u >> 16) & w_mask);
            if (tex_alpha[ti] >= 128u) { *fp = tex_px[ti]; *zp = zval; }
        }
        fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
    }
}

__attribute__((noinline))
void chunk_fp4_opaque_zro(const RasterParams &rp, uint16_t *fp, uint16_t *zp, const ChunkUVZ &st) {
    int32_t count = st.count;
    if (!zp || count <= 0) return;
    int32_t cur_z = st.z, dz = st.dz, cur_u = st.u, du = st.du, cur_v = st.v, dv = st.dv;
    if (cur_z < 0) cur_z = 0;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
    uint32_t w_mask, h_mask;
    int32_t w_shift;
    resolve_mip(rp, cur_u, du, cur_v, dv, tex_px, tex_alpha, w_mask, h_mask, w_shift);
    const uint32_t v_rshift = static_cast<uint32_t>(16 - w_shift);
    const uint32_t h_mask_sh = h_mask << w_shift;

    if ((reinterpret_cast<uintptr_t>(zp) & 2u) == 0u) {
        while (count >= 2) {
            uint32_t zpair = *reinterpret_cast<const uint32_t *>(zp);
            int32_t next_z = cur_z + dz;
            uint16_t z0 = static_cast<uint16_t>(cur_z >> 8);
            uint16_t z1 = static_cast<uint16_t>(next_z >> 8);
            uint32_t u1 = static_cast<uint32_t>(cur_u + du);
            uint32_t v1 = static_cast<uint32_t>(cur_v + dv);
            if (z0 <= (zpair & 0xFFFFu)) {
                uint32_t ti0 = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                               (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                fp[0] = tex_px[ti0];
            }
            if (z1 <= (zpair >> 16)) {
                uint32_t ti1 = ((v1 >> v_rshift) & h_mask_sh) | ((u1 >> 16) & w_mask);
                fp[1] = tex_px[ti1];
            }
            fp += 2; zp += 2;
            cur_z = next_z + dz; cur_u = static_cast<int32_t>(u1) + du; cur_v = static_cast<int32_t>(v1) + dv;
            count -= 2;
        }
    }
    while (count--) {
        uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
        if (zval <= *zp) {
            uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                          (static_cast<uint32_t>(cur_u >> 16) & w_mask);
            *fp = tex_px[ti];
        }
        fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
    }
}

__attribute__((noinline))
void chunk_fp5_alpha_zro(const RasterParams &rp, uint16_t *fp, uint16_t *zp, const ChunkUVZ &st) {
    int32_t count = st.count;
    if (!zp || count <= 0) return;
    int32_t cur_z = st.z, dz = st.dz, cur_u = st.u, du = st.du, cur_v = st.v, dv = st.dv;
    if (cur_z < 0) cur_z = 0;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
    uint32_t w_mask, h_mask;
    int32_t w_shift;
    resolve_mip(rp, cur_u, du, cur_v, dv, tex_px, tex_alpha, w_mask, h_mask, w_shift);
    const uint32_t v_rshift = static_cast<uint32_t>(16 - w_shift);
    const uint32_t h_mask_sh = h_mask << w_shift;

    if ((reinterpret_cast<uintptr_t>(zp) & 2u) && count > 0) {
        uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
        if (zval <= *zp) {
            uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                          (static_cast<uint32_t>(cur_u >> 16) & w_mask);
            uint8_t a = tex_alpha[ti];
            if (a >= 252u) *fp = tex_px[ti];
            else if (a > 0u) *fp = blend_rgb565_a8(tex_px[ti], *fp, a);
        }
        fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv; count--;
    }
    if ((reinterpret_cast<uintptr_t>(zp) & 2u) == 0u) {
        while (count >= 2) {
            uint32_t zpair = *reinterpret_cast<const uint32_t *>(zp);
            int32_t next_z = cur_z + dz;
            uint16_t z0 = static_cast<uint16_t>(cur_z >> 8);
            uint16_t z1 = static_cast<uint16_t>(next_z >> 8);
            uint32_t u1 = static_cast<uint32_t>(cur_u + du);
            uint32_t v1 = static_cast<uint32_t>(cur_v + dv);
            if (z0 <= (zpair & 0xFFFFu)) {
                uint32_t ti0 = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                               (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                uint8_t a = tex_alpha[ti0];
                if (a >= 252u) fp[0] = tex_px[ti0];
                else if (a > 0u) fp[0] = blend_rgb565_a8(tex_px[ti0], fp[0], a);
            }
            if (z1 <= (zpair >> 16)) {
                uint32_t ti1 = ((v1 >> v_rshift) & h_mask_sh) | ((u1 >> 16) & w_mask);
                uint8_t a = tex_alpha[ti1];
                if (a >= 252u) fp[1] = tex_px[ti1];
                else if (a > 0u) fp[1] = blend_rgb565_a8(tex_px[ti1], fp[1], a);
            }
            fp += 2; zp += 2;
            cur_z = next_z + dz; cur_u = static_cast<int32_t>(u1) + du; cur_v = static_cast<int32_t>(v1) + dv;
            count -= 2;
        }
    }
    while (count--) {
        uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
        if (zval <= *zp) {
            uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                          (static_cast<uint32_t>(cur_u >> 16) & w_mask);
            uint8_t a = tex_alpha[ti];
            if (a >= 252u) *fp = tex_px[ti];
            else if (a > 0u) *fp = blend_rgb565_a8(tex_px[ti], *fp, a);
        }
        fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
    }
}

__attribute__((noinline))
void chunk_fp6_alpha_zrw(const RasterParams &rp, uint16_t *fp, uint16_t *zp, const ChunkUVZ &st) {
    int32_t count = st.count;
    if (!zp || count <= 0) return;
    int32_t cur_z = st.z, dz = st.dz, cur_u = st.u, du = st.du, cur_v = st.v, dv = st.dv;
    if (cur_z < 0) cur_z = 0;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
    uint32_t w_mask, h_mask;
    int32_t w_shift;
    resolve_mip(rp, cur_u, du, cur_v, dv, tex_px, tex_alpha, w_mask, h_mask, w_shift);
    const uint32_t v_rshift = static_cast<uint32_t>(16 - w_shift);
    const uint32_t h_mask_sh = h_mask << w_shift;

    if ((reinterpret_cast<uintptr_t>(zp) & 2u) && count > 0) {
        uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
        if (zval <= *zp) {
            uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                          (static_cast<uint32_t>(cur_u >> 16) & w_mask);
            uint8_t a = tex_alpha[ti];
            if (a >= 252u) { *fp = tex_px[ti]; *zp = zval; }
            else if (a > 0u) { *fp = blend_rgb565_a8(tex_px[ti], *fp, a); if (a >= 128u) *zp = zval; }
        }
        fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv; count--;
    }
    if ((reinterpret_cast<uintptr_t>(zp) & 2u) == 0u) {
        while (count >= 2) {
            uint32_t zpair = *reinterpret_cast<const uint32_t *>(zp);
            int32_t next_z = cur_z + dz;
            uint16_t z0 = static_cast<uint16_t>(cur_z >> 8);
            uint16_t z1 = static_cast<uint16_t>(next_z >> 8);
            uint32_t u1 = static_cast<uint32_t>(cur_u + du);
            uint32_t v1 = static_cast<uint32_t>(cur_v + dv);
            if (z0 <= (zpair & 0xFFFFu)) {
                uint32_t ti0 = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                               (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                uint8_t a = tex_alpha[ti0];
                if (a >= 252u) { fp[0] = tex_px[ti0]; zp[0] = z0; }
                else if (a > 0u) { fp[0] = blend_rgb565_a8(tex_px[ti0], fp[0], a); if (a >= 128u) zp[0] = z0; }
            }
            if (z1 <= (zpair >> 16)) {
                uint32_t ti1 = ((v1 >> v_rshift) & h_mask_sh) | ((u1 >> 16) & w_mask);
                uint8_t a = tex_alpha[ti1];
                if (a >= 252u) { fp[1] = tex_px[ti1]; zp[1] = z1; }
                else if (a > 0u) { fp[1] = blend_rgb565_a8(tex_px[ti1], fp[1], a); if (a >= 128u) zp[1] = z1; }
            }
            fp += 2; zp += 2;
            cur_z = next_z + dz; cur_u = static_cast<int32_t>(u1) + du; cur_v = static_cast<int32_t>(v1) + dv;
            count -= 2;
        }
    }
    while (count--) {
        uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
        if (zval <= *zp) {
            uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                          (static_cast<uint32_t>(cur_u >> 16) & w_mask);
            uint8_t a = tex_alpha[ti];
            if (a >= 252u) { *fp = tex_px[ti]; *zp = zval; }
            else if (a > 0u) { *fp = blend_rgb565_a8(tex_px[ti], *fp, a); if (a >= 128u) *zp = zval; }
        }
        fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
    }
}

__attribute__((noinline))
void chunk_fp8_clamp_opaque(const RasterParams &rp, uint16_t *fp, uint16_t *zp, const ChunkUVZ &st) {
    int32_t count = st.count;
    if (!zp || count <= 0) return;
    int32_t cur_z = st.z, dz = st.dz, cur_u = st.u, du = st.du, cur_v = st.v, dv = st.dv;
    if (cur_z < 0) cur_z = 0;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
    uint32_t w_mask, h_mask;
    int32_t w_shift;
    resolve_mip(rp, cur_u, du, cur_v, dv, tex_px, tex_alpha, w_mask, h_mask, w_shift);
    const uint32_t v_rshift = static_cast<uint32_t>(16 - w_shift);
    const uint32_t h_mask_sh = h_mask << w_shift;

    int32_t u0 = cur_u >> 16, u1 = (cur_u + du * (count - 1)) >> 16;
    int32_t v0 = cur_v >> 16, v1 = (cur_v + dv * (count - 1)) >> 16;
    if (static_cast<uint32_t>(u0) <= w_mask && static_cast<uint32_t>(u1) <= w_mask &&
        static_cast<uint32_t>(v0) <= h_mask && static_cast<uint32_t>(v1) <= h_mask) {
        draw_pot_opaque_zrw(tex_px, w_mask, v_rshift, h_mask_sh,
                            fp, zp, count, cur_z, dz, cur_u, du, cur_v, dv);
        return;
    }
    const bool clamp_s = rp.clamp_s;
    const bool clamp_t = rp.clamp_t;
    while (count--) {
        uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
        if (zval <= *zp) {
            int32_t tx = cur_u >> 16;
            int32_t ty = cur_v >> 16;
            if (clamp_s) {
                if (static_cast<uint32_t>(tx) > w_mask) tx = (tx < 0) ? 0 : static_cast<int32_t>(w_mask);
            } else {
                tx = static_cast<int32_t>(static_cast<uint32_t>(tx) & w_mask);
            }
            if (clamp_t) {
                if (static_cast<uint32_t>(ty) > h_mask) ty = (ty < 0) ? 0 : static_cast<int32_t>(h_mask);
            } else {
                ty = static_cast<int32_t>(static_cast<uint32_t>(ty) & h_mask);
            }
            *fp = tex_px[(static_cast<uint32_t>(ty) << w_shift) | static_cast<uint32_t>(tx)];
            *zp = zval;
        }
        fp++; zp++;
        cur_z += dz; cur_u += du; cur_v += dv;
    }
}

__attribute__((noinline))
void chunk_fp10_add(const RasterParams &rp, uint16_t *fp, uint16_t *zp, const ChunkUVZ &st) {
    int32_t count = st.count;
    if (!zp || count <= 0) return;
    int32_t cur_z = st.z, dz = st.dz, cur_u = st.u, du = st.du, cur_v = st.v, dv = st.dv;
    if (cur_z < 0) cur_z = 0;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
    uint32_t w_mask, h_mask;
    int32_t w_shift;
    resolve_mip(rp, cur_u, du, cur_v, dv, tex_px, tex_alpha, w_mask, h_mask, w_shift);
    const uint32_t v_rshift = static_cast<uint32_t>(16 - w_shift);
    const uint32_t h_mask_sh = h_mask << w_shift;

    int32_t u0 = cur_u >> 16, u1 = (cur_u + du * (count - 1)) >> 16;
    int32_t v0 = cur_v >> 16, v1 = (cur_v + dv * (count - 1)) >> 16;
    bool need_clamp = (rp.clamp_s || rp.clamp_t) &&
                      !(static_cast<uint32_t>(u0) <= w_mask && static_cast<uint32_t>(u1) <= w_mask &&
                        static_cast<uint32_t>(v0) <= h_mask && static_cast<uint32_t>(v1) <= h_mask);
    const bool zw = rp.z_write;
    if (!need_clamp) {
        if (rp.use_colorkey) {
            while (count--) {
                uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                if (zval <= *zp) {
                    uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                  (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                    uint16_t c = tex_px[ti];
                    if (c != 0xF81Fu) { *fp = add_sat_565(*fp, c); if (zw) *zp = zval; }
                }
                fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
            }
        } else if (!tex_alpha) {
            while (count--) {
                uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                if (zval <= *zp) {
                    uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                  (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                    *fp = add_sat_565(*fp, tex_px[ti]);
                    if (zw) *zp = zval;
                }
                fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
            }
        } else {
            while (count--) {
                uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                if (zval <= *zp) {
                    uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                  (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                    uint8_t a = tex_alpha[ti];
                    if (a > 0u) {
                        uint16_t c = tex_px[ti];
                        if (a < 252u) c = scale_rgb565_a8(c, a);
                        *fp = add_sat_565(*fp, c);
                        if (zw) *zp = zval;
                    }
                }
                fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
            }
        }
    } else {
        const bool clamp_s = rp.clamp_s;
        const bool clamp_t = rp.clamp_t;
        while (count--) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                int32_t tx = cur_u >> 16;
                int32_t ty = cur_v >> 16;
                if (clamp_s) {
                    if (static_cast<uint32_t>(tx) > w_mask) tx = (tx < 0) ? 0 : static_cast<int32_t>(w_mask);
                } else {
                    tx = static_cast<int32_t>(static_cast<uint32_t>(tx) & w_mask);
                }
                if (clamp_t) {
                    if (static_cast<uint32_t>(ty) > h_mask) ty = (ty < 0) ? 0 : static_cast<int32_t>(h_mask);
                } else {
                    ty = static_cast<int32_t>(static_cast<uint32_t>(ty) & h_mask);
                }
                uint32_t ti = (static_cast<uint32_t>(ty) << w_shift) | static_cast<uint32_t>(tx);
                if (rp.use_colorkey) {
                    uint16_t c = tex_px[ti];
                    if (c != 0xF81Fu) { *fp = add_sat_565(*fp, c); if (zw) *zp = zval; }
                } else if (!tex_alpha) {
                    *fp = add_sat_565(*fp, tex_px[ti]);
                    if (zw) *zp = zval;
                } else {
                    uint8_t a = tex_alpha[ti];
                    if (a > 0u) {
                        uint16_t c = tex_px[ti];
                        if (a < 252u) c = scale_rgb565_a8(c, a);
                        *fp = add_sat_565(*fp, c);
                        if (zw) *zp = zval;
                    }
                }
            }
            fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
        }
    }
}

__attribute__((noinline))
void chunk_fp11_clamp_alpha_zro(const RasterParams &rp, uint16_t *fp, uint16_t *zp, const ChunkUVZ &st) {
    int32_t count = st.count;
    if (!zp || count <= 0) return;
    int32_t cur_z = st.z, dz = st.dz, cur_u = st.u, du = st.du, cur_v = st.v, dv = st.dv;
    if (cur_z < 0) cur_z = 0;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
    uint32_t w_mask, h_mask;
    int32_t w_shift;
    resolve_mip(rp, cur_u, du, cur_v, dv, tex_px, tex_alpha, w_mask, h_mask, w_shift);
    const uint32_t v_rshift = static_cast<uint32_t>(16 - w_shift);
    const uint32_t h_mask_sh = h_mask << w_shift;

    int32_t u0 = cur_u >> 16, u1 = (cur_u + du * (count - 1)) >> 16;
    int32_t v0 = cur_v >> 16, v1 = (cur_v + dv * (count - 1)) >> 16;
    bool in_bounds = (static_cast<uint32_t>(u0) <= w_mask && static_cast<uint32_t>(u1) <= w_mask &&
                      static_cast<uint32_t>(v0) <= h_mask && static_cast<uint32_t>(v1) <= h_mask);
    if (in_bounds) {
        if (rp.use_colorkey) {
            while (count--) {
                uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                if (zval <= *zp) {
                    uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                  (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                    uint16_t c = tex_px[ti];
                    if (c != 0xF81Fu) *fp = c;
                }
                fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
            }
        } else {
            while (count--) {
                uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                if (zval <= *zp) {
                    uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                  (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                    uint8_t a = tex_alpha[ti];
                    if (a >= 252u) *fp = tex_px[ti];
                    else if (a > 0u) *fp = blend_rgb565_a8(tex_px[ti], *fp, a);
                }
                fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
            }
        }
    } else {
        const bool clamp_s = rp.clamp_s;
        const bool clamp_t = rp.clamp_t;
        while (count--) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                int32_t tx = cur_u >> 16;
                int32_t ty = cur_v >> 16;
                if (clamp_s) {
                    if (static_cast<uint32_t>(tx) > w_mask) tx = (tx < 0) ? 0 : static_cast<int32_t>(w_mask);
                } else {
                    tx = static_cast<int32_t>(static_cast<uint32_t>(tx) & w_mask);
                }
                if (clamp_t) {
                    if (static_cast<uint32_t>(ty) > h_mask) ty = (ty < 0) ? 0 : static_cast<int32_t>(h_mask);
                } else {
                    ty = static_cast<int32_t>(static_cast<uint32_t>(ty) & h_mask);
                }
                uint32_t ti = (static_cast<uint32_t>(ty) << w_shift) | static_cast<uint32_t>(tx);
                if (rp.use_colorkey) {
                    uint16_t c = tex_px[ti];
                    if (c != 0xF81Fu) *fp = c;
                } else {
                    uint8_t a = tex_alpha[ti];
                    if (a >= 252u) *fp = tex_px[ti];
                    else if (a > 0u) *fp = blend_rgb565_a8(tex_px[ti], *fp, a);
                }
            }
            fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
        }
    }
}

__attribute__((noinline))
void draw_affine_chunk_rgb(const RasterParams &rp, uint16_t *fb_row, uint16_t *zb_row,
                           int32_t x_start, const ChunkUVZ &st, const ChunkRGB &rgb) {
    int32_t count = st.count;
    if (count <= 0) return;
    int32_t cur_z = st.z, dz = st.dz;
    int32_t cur_u = st.u, du = st.du, cur_v = st.v, dv = st.dv;
    int32_t cur_r = rgb.r, dr = rgb.dr, cur_g = rgb.g, dg = rgb.dg, cur_b = rgb.b, db = rgb.db;
    const bool flat_rgb = rgb.flat_rgb;
    const bool gray_rgb = rgb.gray_rgb;

    const uint16_t *tex_px = rp.tex_px;
    const uint8_t *tex_alpha = rp.tex_alpha;
    uint32_t w_mask = rp.w_mask;
    uint32_t h_mask = rp.h_mask;
    int32_t w_shift = rp.w_shift;
    if (rp.fast_path != 0) {
        resolve_mip(rp, cur_u, du, cur_v, dv, tex_px, tex_alpha, w_mask, h_mask, w_shift);
    }
    const uint32_t v_rshift = static_cast<uint32_t>(16 - w_shift);
    const uint32_t h_mask_sh = h_mask << w_shift;

    if (rp.fast_path == 7 && zb_row) {
        /* PoT opaque texture + MODULATE (Gouraud or flat), Z-test ON, Z-write ON */
        uint16_t *fp = fb_row + x_start;
        uint16_t *zp = zb_row + x_start;
        if (flat_rgb) {
            uint32_t cr = static_cast<uint32_t>(cur_r < 0 ? 0 : (cur_r > 65280 ? 255 : (cur_r >> 8)));
            uint32_t cg = static_cast<uint32_t>(cur_g < 0 ? 0 : (cur_g > 65280 ? 255 : (cur_g >> 8)));
            uint32_t cb = static_cast<uint32_t>(cur_b < 0 ? 0 : (cur_b > 65280 ? 255 : (cur_b >> 8)));
            if ((cr & cg & cb) >= 255u) {
                draw_pot_opaque_zrw(tex_px, w_mask, v_rshift, h_mask_sh,
                                    fp, zp, count, cur_z, dz, cur_u, du, cur_v, dv);
            } else if (gray_rgb) {
                uint32_t s5 = (cr + 4u) >> 3;
                while (count--) {
                    uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                    if (zval <= *zp) {
                        uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                      (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                        *fp = swar_modulate_565(tex_px[ti], s5);
                        *zp = zval;
                    }
                    fp++; zp++;
                    cur_z += dz; cur_u += du; cur_v += dv;
                }
            } else {
                while (count--) {
                    uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                    if (zval <= *zp) {
                        uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                      (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                        uint16_t tc = tex_px[ti];
                        uint32_t r = (((tc >> 11) & 0x1Fu) * cr) >> 8;
                        uint32_t g = (((tc >> 5) & 0x3Fu) * cg) >> 8;
                        uint32_t b = ((tc & 0x1Fu) * cb) >> 8;
                        *fp = static_cast<uint16_t>((r << 11) | (g << 5) | b);
                        *zp = zval;
                    }
                    fp++; zp++;
                    cur_z += dz; cur_u += du; cur_v += dv;
                }
            }
            return;
        }
        int32_t last_i = count - 1;
        uint32_t ur0 = static_cast<uint32_t>(cur_r);
        uint32_t ur1 = static_cast<uint32_t>(cur_r + dr * last_i);
        if (gray_rgb && (ur0 | ur1) <= 65535u) {
            while (count--) {
                uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                if (zval <= *zp) {
                    uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                  (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                    uint32_t s5 = static_cast<uint32_t>(cur_r + 1024) >> 11;
                    *fp = swar_modulate_565(tex_px[ti], s5);
                    *zp = zval;
                }
                fp++; zp++;
                cur_z += dz; cur_u += du; cur_v += dv;
                cur_r += dr;
            }
            return;
        }
        uint32_t ug0 = static_cast<uint32_t>(cur_g);
        uint32_t ug1 = static_cast<uint32_t>(cur_g + dg * last_i);
        uint32_t ub0 = static_cast<uint32_t>(cur_b);
        uint32_t ub1 = static_cast<uint32_t>(cur_b + db * last_i);
        if ((ur0 | ur1 | ug0 | ug1 | ub0 | ub1) <= 65535u) {
            while (count--) {
                uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                if (zval <= *zp) {
                    uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                  (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                    uint16_t tc = tex_px[ti];
                    uint32_t cr = static_cast<uint32_t>(cur_r) >> 8;
                    uint32_t cg = static_cast<uint32_t>(cur_g) >> 8;
                    uint32_t cb = static_cast<uint32_t>(cur_b) >> 8;
                    uint32_t r = (((tc >> 11) & 0x1Fu) * cr) >> 8;
                    uint32_t g = (((tc >> 5) & 0x3Fu) * cg) >> 8;
                    uint32_t b = ((tc & 0x1Fu) * cb) >> 8;
                    *fp = static_cast<uint16_t>((r << 11) | (g << 5) | b);
                    *zp = zval;
                }
                fp++; zp++;
                cur_z += dz; cur_u += du; cur_v += dv;
                cur_r += dr; cur_g += dg; cur_b += db;
            }
            return;
        }
        while (count--) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                              (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                uint16_t tc = tex_px[ti];
                uint32_t cr = static_cast<uint32_t>(cur_r >> 8);
                if (cr > 255u) cr = (cur_r < 0) ? 0u : 255u;
                uint32_t cg = static_cast<uint32_t>(cur_g >> 8);
                if (cg > 255u) cg = (cur_g < 0) ? 0u : 255u;
                uint32_t cb = static_cast<uint32_t>(cur_b >> 8);
                if (cb > 255u) cb = (cur_b < 0) ? 0u : 255u;
                uint32_t r = (((tc >> 11) & 0x1Fu) * cr) >> 8;
                uint32_t g = (((tc >> 5) & 0x3Fu) * cg) >> 8;
                uint32_t b = ((tc & 0x1Fu) * cb) >> 8;
                *fp = static_cast<uint16_t>((r << 11) | (g << 5) | b);
                *zp = zval;
            }
            fp++; zp++;
            cur_z += dz; cur_u += du; cur_v += dv;
            cur_r += dr; cur_g += dg; cur_b += db;
        }
        return;
    }

    if (rp.fast_path == 9 && zb_row) {
        /* PoT clamped/mixed alpha texture (cutout + soft alpha), Z-test + Z-write, optional MODULATE/VColor */
        const bool clamp_s = rp.clamp_s;
        const bool clamp_t = rp.clamp_t;
        uint16_t *fp = fb_row + x_start;
        uint16_t *zp = zb_row + x_start;
        if (flat_rgb) {
            uint32_t cr = static_cast<uint32_t>(cur_r < 0 ? 0 : (cur_r > 65280 ? 255 : (cur_r >> 8)));
            uint32_t cg = static_cast<uint32_t>(cur_g < 0 ? 0 : (cur_g > 65280 ? 255 : (cur_g >> 8)));
            uint32_t cb = static_cast<uint32_t>(cur_b < 0 ? 0 : (cur_b > 65280 ? 255 : (cur_b >> 8)));
            if ((cr & cg & cb) >= 255u) {
                int32_t u0 = cur_u >> 16, u1 = (cur_u + du * (count - 1)) >> 16;
                int32_t v0 = cur_v >> 16, v1 = (cur_v + dv * (count - 1)) >> 16;
                bool in_bounds = (static_cast<uint32_t>(u0) <= w_mask && static_cast<uint32_t>(u1) <= w_mask &&
                                  static_cast<uint32_t>(v0) <= h_mask && static_cast<uint32_t>(v1) <= h_mask);
                if (in_bounds && rp.use_colorkey) {
                    if (cur_z < 0) cur_z = 0;
                    while (count--) {
                        uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                        if (zval <= *zp) {
                            uint32_t ti = ((static_cast<uint32_t>(cur_v) >> v_rshift) & h_mask_sh) |
                                          (static_cast<uint32_t>(cur_u >> 16) & w_mask);
                            uint16_t c = tex_px[ti];
                            if (c != 0xF81Fu) { *fp = c; *zp = zval; }
                        }
                        fp++; zp++; cur_z += dz; cur_u += du; cur_v += dv;
                    }
                    return;
                }
                while (count--) {
                    int32_t zi = cur_z >> 8;
                    if (zi < 0) zi = 0;
                    uint16_t zval = static_cast<uint16_t>(zi);
                    if (zval <= *zp) {
                        int32_t tx = cur_u >> 16;
                        int32_t ty = cur_v >> 16;
                        if (clamp_s) {
                            if (static_cast<uint32_t>(tx) > w_mask) tx = (tx < 0) ? 0 : static_cast<int32_t>(w_mask);
                        } else {
                            tx = static_cast<int32_t>(static_cast<uint32_t>(tx) & w_mask);
                        }
                        if (clamp_t) {
                            if (static_cast<uint32_t>(ty) > h_mask) ty = (ty < 0) ? 0 : static_cast<int32_t>(h_mask);
                        } else {
                            ty = static_cast<int32_t>(static_cast<uint32_t>(ty) & h_mask);
                        }
                        uint32_t ti = (static_cast<uint32_t>(ty) << w_shift) | static_cast<uint32_t>(tx);
                        if (rp.use_colorkey) {
                            uint16_t c = tex_px[ti];
                            if (c != 0xF81Fu) { *fp = c; *zp = zval; }
                        } else {
                            uint8_t a = tex_alpha[ti];
                            if (a >= 252u) {
                                *fp = tex_px[ti];
                                *zp = zval;
                            } else if (a > 0u) {
                                *fp = blend_rgb565_a8(tex_px[ti], *fp, a);
                                if (a >= 128u) *zp = zval;
                            }
                        }
                    }
                    fp++; zp++;
                    cur_z += dz; cur_u += du; cur_v += dv;
                }
            } else {
                while (count--) {
                    int32_t zi = cur_z >> 8;
                    if (zi < 0) zi = 0;
                    uint16_t zval = static_cast<uint16_t>(zi);
                    if (zval <= *zp) {
                        int32_t tx = cur_u >> 16;
                        int32_t ty = cur_v >> 16;
                        if (clamp_s) {
                            if (static_cast<uint32_t>(tx) > w_mask) tx = (tx < 0) ? 0 : static_cast<int32_t>(w_mask);
                        } else {
                            tx = static_cast<int32_t>(static_cast<uint32_t>(tx) & w_mask);
                        }
                        if (clamp_t) {
                            if (static_cast<uint32_t>(ty) > h_mask) ty = (ty < 0) ? 0 : static_cast<int32_t>(h_mask);
                        } else {
                            ty = static_cast<int32_t>(static_cast<uint32_t>(ty) & h_mask);
                        }
                        uint32_t ti = (static_cast<uint32_t>(ty) << w_shift) | static_cast<uint32_t>(tx);
                        uint8_t a = tex_alpha[ti];
                        if (a > 0u) {
                            uint16_t tc = tex_px[ti];
                            uint32_t r = (((tc >> 11) & 0x1Fu) * cr) >> 8;
                            uint32_t g = (((tc >> 5) & 0x3Fu) * cg) >> 8;
                            uint32_t b = ((tc & 0x1Fu) * cb) >> 8;
                            uint16_t color = static_cast<uint16_t>((r << 11) | (g << 5) | b);
                            if (a >= 252u) {
                                *fp = color;
                                *zp = zval;
                            } else {
                                *fp = blend_rgb565_a8(color, *fp, a);
                                if (a >= 128u) *zp = zval;
                            }
                        }
                    }
                    fp++; zp++;
                    cur_z += dz; cur_u += du; cur_v += dv;
                }
            }
            return;
        }
        while (count--) {
            int32_t zi = cur_z >> 8;
            if (zi < 0) zi = 0;
            uint16_t zval = static_cast<uint16_t>(zi);
            if (zval <= *zp) {
                int32_t tx = cur_u >> 16;
                int32_t ty = cur_v >> 16;
                if (clamp_s) {
                    if (static_cast<uint32_t>(tx) > w_mask) tx = (tx < 0) ? 0 : static_cast<int32_t>(w_mask);
                } else {
                    tx = static_cast<int32_t>(static_cast<uint32_t>(tx) & w_mask);
                }
                if (clamp_t) {
                    if (static_cast<uint32_t>(ty) > h_mask) ty = (ty < 0) ? 0 : static_cast<int32_t>(h_mask);
                } else {
                    ty = static_cast<int32_t>(static_cast<uint32_t>(ty) & h_mask);
                }
                uint32_t ti = (static_cast<uint32_t>(ty) << w_shift) | static_cast<uint32_t>(tx);
                uint8_t a = tex_alpha[ti];
                if (a > 0u) {
                    uint16_t tc = tex_px[ti];
                    uint32_t cr = static_cast<uint32_t>(cur_r >> 8);
                    if (cr > 255u) cr = (cur_r < 0) ? 0u : 255u;
                    uint32_t cg = static_cast<uint32_t>(cur_g >> 8);
                    if (cg > 255u) cg = (cur_g < 0) ? 0u : 255u;
                    uint32_t cb = static_cast<uint32_t>(cur_b >> 8);
                    if (cb > 255u) cb = (cur_b < 0) ? 0u : 255u;
                    uint32_t r = (((tc >> 11) & 0x1Fu) * cr) >> 8;
                    uint32_t g = (((tc >> 5) & 0x3Fu) * cg) >> 8;
                    uint32_t b = ((tc & 0x1Fu) * cb) >> 8;
                    uint16_t color = static_cast<uint16_t>((r << 11) | (g << 5) | b);
                    if (a >= 252u) {
                        *fp = color;
                        *zp = zval;
                    } else {
                        *fp = blend_rgb565_a8(color, *fp, a);
                        if (a >= 128u) *zp = zval;
                    }
                }
            }
            fp++; zp++;
            cur_z += dz; cur_u += du; cur_v += dv;
            cur_r += dr; cur_g += dg; cur_b += db;
        }
        return;
    }

    int32_t x_end = x_start + count - 1;
    for (int32_t x = x_start; x <= x_end; x++) {
        int32_t zi = cur_z >> 8;
        uint16_t zval = static_cast<uint16_t>(zi < 0 ? 0 : (zi > 65535 ? 65535 : zi));
        if (!rp.z_test || !zb_row || zval <= zb_row[x]) {
            uint16_t color;
            uint8_t tex_a = 255u;
            if (rp.has_tex) {
                size_t ti;
                if (rp.tex_pot) {
                    int32_t tx = cur_u >> 16;
                    int32_t ty = cur_v >> 16;
                    if (rp.clamp_s) {
                        if (static_cast<uint32_t>(tx) > w_mask) tx = (tx < 0) ? 0 : static_cast<int32_t>(w_mask);
                    } else {
                        tx = static_cast<int32_t>(static_cast<uint32_t>(tx) & w_mask);
                    }
                    if (rp.clamp_t) {
                        if (static_cast<uint32_t>(ty) > h_mask) ty = (ty < 0) ? 0 : static_cast<int32_t>(h_mask);
                    } else {
                        ty = static_cast<int32_t>(static_cast<uint32_t>(ty) & h_mask);
                    }
                    ti = (static_cast<size_t>(ty) << w_shift) | static_cast<size_t>(tx);
                } else {
                    int32_t tx = cur_u >> 16;
                    int32_t ty = cur_v >> 16;
                    if (rp.clamp_s) {
                        if (tx < 0) tx = 0;
                        else if (tx >= rp.tex_w) tx = rp.tex_w - 1;
                    } else {
                        tx %= rp.tex_w;
                        if (tx < 0) tx += rp.tex_w;
                    }
                    if (rp.clamp_t) {
                        if (ty < 0) ty = 0;
                        else if (ty >= rp.tex_h) ty = rp.tex_h - 1;
                    } else {
                        ty %= rp.tex_h;
                        if (ty < 0) ty += rp.tex_h;
                    }
                    ti = static_cast<size_t>(ty) * static_cast<size_t>(rp.tex_w) + static_cast<size_t>(tx);
                }
                if (tex_alpha) {
                    tex_a = tex_alpha[ti];
                    if (rp.blend_mode == MIDP_3D_BLEND_ALPHA || rp.blend_mode == MIDP_3D_BLEND_ADD) {
                        if (tex_a == 0u) {
                            cur_z += dz; cur_u += du; cur_v += dv;
                            cur_r += dr; cur_g += dg; cur_b += db;
                            continue;
                        }
                    } else if (tex_a < 128u) {
                        cur_z += dz; cur_u += du; cur_v += dv;
                        cur_r += dr; cur_g += dg; cur_b += db;
                        continue;
                    }
                }
                uint16_t tc = tex_px[ti];
                if (rp.need_rgb) {
                    uint32_t cr = static_cast<uint32_t>(cur_r < 0 ? 0 : (cur_r > 65280 ? 255 : (cur_r >> 8)));
                    uint32_t cg = static_cast<uint32_t>(cur_g < 0 ? 0 : (cur_g > 65280 ? 255 : (cur_g >> 8)));
                    uint32_t cb = static_cast<uint32_t>(cur_b < 0 ? 0 : (cur_b > 65280 ? 255 : (cur_b >> 8)));
                    uint32_t r = (((tc >> 11) & 0x1Fu) * cr) >> 8;
                    uint32_t g = (((tc >> 5) & 0x3Fu) * cg) >> 8;
                    uint32_t b = ((tc & 0x1Fu) * cb) >> 8;
                    color = static_cast<uint16_t>((r << 11) | (g << 5) | b);
                } else {
                    color = tc;
                }
            } else {
                uint8_t cr = static_cast<uint8_t>(cur_r < 0 ? 0 : (cur_r > 65280 ? 255 : (cur_r >> 8)));
                uint8_t cg = static_cast<uint8_t>(cur_g < 0 ? 0 : (cur_g > 65280 ? 255 : (cur_g >> 8)));
                uint8_t cb = static_cast<uint8_t>(cur_b < 0 ? 0 : (cur_b > 65280 ? 255 : (cur_b >> 8)));
                color = pack_565(cr, cg, cb);
            }

            if (rp.blend_mode == MIDP_3D_BLEND_ALPHA) {
                if (tex_a >= 252u) {
                    fb_row[x] = color;
                } else {
                    fb_row[x] = blend_rgb565_a8(color, fb_row[x], tex_a);
                }
            } else if (rp.blend_mode == MIDP_3D_BLEND_ADD) {
                if (tex_a < 252u) {
                    color = scale_rgb565_a8(color, tex_a);
                }
                fb_row[x] = add_sat_565(fb_row[x], color);
            } else if (rp.blend_mode == MIDP_3D_BLEND_HALF) {
                uint16_t bg = fb_row[x];
                fb_row[x] = static_cast<uint16_t>(((color & 0xF7DEu) >> 1) + ((bg & 0xF7DEu) >> 1));
            } else if (rp.blend_mode == MIDP_3D_BLEND_SUB) {
                uint16_t bg = fb_row[x];
                int32_t r = static_cast<int32_t>((bg >> 11) & 0x1Fu) - static_cast<int32_t>((color >> 11) & 0x1Fu);
                int32_t g = static_cast<int32_t>((bg >> 5) & 0x3Fu) - static_cast<int32_t>((color >> 5) & 0x3Fu);
                int32_t b = static_cast<int32_t>(bg & 0x1Fu) - static_cast<int32_t>(color & 0x1Fu);
                if (r < 0) r = 0;
                if (g < 0) g = 0;
                if (b < 0) b = 0;
                fb_row[x] = static_cast<uint16_t>((static_cast<uint32_t>(r) << 11) |
                                                  (static_cast<uint32_t>(g) << 5) |
                                                  static_cast<uint32_t>(b));
            } else {
                fb_row[x] = color;
            }
            if (rp.z_write && zb_row && (rp.blend_mode != MIDP_3D_BLEND_ALPHA || tex_a >= 128u)) {
                zb_row[x] = zval;
            }
        }
        cur_z += dz; cur_u += du; cur_v += dv;
        cur_r += dr; cur_g += dg; cur_b += db;
    }
}

struct TriGrads {
    int64_t duq, dvq;
    int32_t dz;
    int32_t du, dv;
    int32_t dq24;
    int32_t dr, dg, db;
    bool flat_rgb;
    bool gray_rgb;
    bool valid;
};

static inline void emit_chunk(const RasterParams &rp, uint16_t *fb_row, uint16_t *zb_row,
                              int32_t x, const ChunkUVZ &st, const ChunkRGB &rgb) {
    if (rp.chunk_fn != nullptr) {
        rp.chunk_fn(rp, fb_row + x, zb_row ? (zb_row + x) : nullptr, st);
    } else {
        draw_affine_chunk_rgb(rp, fb_row, zb_row, x, st, rgb);
    }
}

__attribute__((noinline))
void raster_span(const RasterParams &rp, int32_t y, int32_t persp_shift,
                 const TriGrads &tg, const EdgeDDA &ea, const EdgeDDA &eb) {
    const EdgeDDA *L = &ea;
    const EdgeDDA *R = &eb;
    if (L->x > R->x) {
        L = &eb;
        R = &ea;
    }
    int32_t x_start = ceil_pixel_center_q16(L->x);
    int32_t x_end = ceil_pixel_center_q16(R->x) - 1;
    if (x_start < rp.cx0) x_start = rp.cx0;
    if (x_end >= rp.cx1) x_end = rp.cx1 - 1;
    if (x_start > x_end) return;

    int32_t rem = x_end - x_start + 1;
    uint16_t *fb_row = rp.dst->rgb565 + static_cast<size_t>(y) * static_cast<size_t>(rp.dst->width);
    uint16_t *zb_row = (rp.zbuf && y < rp.zbuf_h) ? (rp.zbuf + static_cast<size_t>(y) * static_cast<size_t>(rp.zbuf_w)) : nullptr;

    if (rem == 1) {
        int32_t cur_u = 0, cur_v = 0;
        if (rp.has_tex) {
            if (persp_shift != 0) eval_persp_uv(L->uq, L->vq, L->q24, cur_u, cur_v);
            else { cur_u = L->u; cur_v = L->v; }
        }
        ChunkUVZ st { 1, L->z, 0, cur_u, 0, cur_v, 0 };
        if (rp.chunk_fn != nullptr) {
            rp.chunk_fn(rp, fb_row + x_start, zb_row ? (zb_row + x_start) : nullptr, st);
        } else {
            ChunkRGB rgb { rp.need_rgb ? (L->r >> 8) : 65280, 0, rp.need_rgb ? (L->g >> 8) : 65280, 0,
                           rp.need_rgb ? (L->b >> 8) : 65280, 0, true, tg.gray_rgb };
            draw_affine_chunk_rgb(rp, fb_row, zb_row, x_start, st, rgb);
        }
        return;
    }

    int64_t pre_x_q4 = (((static_cast<int64_t>(x_start) << 16) + 32768LL) - L->x) >> 12;
    if (pre_x_q4 < 0) pre_x_q4 = 0;

    int32_t dz, dr, dg, db, du, dv, dq24;
    int64_t duq, dvq;
    bool flat_rgb;
    const bool gray_rgb = tg.gray_rgb;

    if (tg.valid) {
        dz = tg.dz;
        flat_rgb = tg.flat_rgb;
        dr = tg.dr; dg = tg.dg; db = tg.db;
        du = tg.du; dv = tg.dv;
        duq = tg.duq; dvq = tg.dvq; dq24 = tg.dq24;
    } else {
        int64_t span_q16 = R->x - L->x;
        int32_t span_q4 = (span_q16 >= 4096LL) ? static_cast<int32_t>((span_q16 + 2048LL) >> 12) : 0;
        if (span_q4 <= 0) {
            int32_t cur_u = 0, cur_v = 0;
            if (rp.has_tex) {
                if (persp_shift != 0) eval_persp_uv(L->uq, L->vq, L->q24, cur_u, cur_v);
                else { cur_u = L->u; cur_v = L->v; }
            }
            ChunkUVZ st { rem, L->z, 0, cur_u, 0, cur_v, 0 };
            if (rp.chunk_fn != nullptr) {
                rp.chunk_fn(rp, fb_row + x_start, zb_row ? (zb_row + x_start) : nullptr, st);
            } else {
                ChunkRGB rgb { rp.need_rgb ? (L->r >> 8) : 65280, 0, rp.need_rgb ? (L->g >> 8) : 65280, 0,
                               rp.need_rgb ? (L->b >> 8) : 65280, 0, true, gray_rgb };
                draw_affine_chunk_rgb(rp, fb_row, zb_row, x_start, st, rgb);
            }
            return;
        }
        uint32_t inv_s = 0u, inv_q30 = 0u;
        int inv_lz = 0;
        const bool small_s = (span_q4 < RCP_LUT_SIZE);
        if (small_s) inv_s = g_rcp_q20[span_q4];
        else inv_q30 = rcp_q30(static_cast<uint32_t>(span_q4), inv_lz);

        auto fstep32 = [&](int64_t diff) -> int32_t {
            return small_s ? mul_rcp20(diff << 4, inv_s)
                           : static_cast<int32_t>(mul_rcp_q30_sh_s64(diff, 4, inv_q30, inv_lz));
        };
        auto fstep64 = [&](int64_t diff) -> int64_t {
            return small_s ? div_step64_q20(diff << 4, span_q4, inv_s)
                           : mul_rcp_q30_sh_s64(diff, 4, inv_q30, inv_lz);
        };

        dz = (rp.fast_path == 3) ? 0 : fstep32(static_cast<int64_t>(R->z) - static_cast<int64_t>(L->z));
        flat_rgb = !rp.need_rgb || (L->r == R->r && L->g == R->g && L->b == R->b);
        dr = flat_rgb ? 0 : fstep32((static_cast<int64_t>(R->r) - static_cast<int64_t>(L->r)) >> 8);
        dg = flat_rgb ? 0 : fstep32((static_cast<int64_t>(R->g) - static_cast<int64_t>(L->g)) >> 8);
        db = flat_rgb ? 0 : fstep32((static_cast<int64_t>(R->b) - static_cast<int64_t>(L->b)) >> 8);
        if (persp_shift != 0) {
            duq = fstep64(R->uq - L->uq);
            dvq = fstep64(R->vq - L->vq);
            dq24 = fstep32(static_cast<int64_t>(R->q24) - static_cast<int64_t>(L->q24));
            du = dv = 0;
        } else if (rp.has_tex) {
            du = fstep32(static_cast<int64_t>(R->u) - static_cast<int64_t>(L->u));
            dv = fstep32(static_cast<int64_t>(R->v) - static_cast<int64_t>(L->v));
            duq = dvq = 0; dq24 = 0;
        } else {
            du = dv = 0; duq = dvq = 0; dq24 = 0;
        }
    }

    int32_t cur_z = L->z + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(dz) * pre_x_q4) >> 4) : 0);
    ChunkRGB rgb;
    if (rp.chunk_fn != nullptr) {
        rgb = { 65280, 0, 65280, 0, 65280, 0, true, true };
    } else {
        rgb.r = rp.need_rgb ? ((L->r >> 8) + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(dr) * pre_x_q4) >> 4) : 0)) : 65280;
        rgb.g = rp.need_rgb ? ((L->g >> 8) + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(dg) * pre_x_q4) >> 4) : 0)) : 65280;
        rgb.b = rp.need_rgb ? ((L->b >> 8) + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(db) * pre_x_q4) >> 4) : 0)) : 65280;
        rgb.dr = dr; rgb.dg = dg; rgb.db = db;
        rgb.flat_rgb = flat_rgb;
        rgb.gray_rgb = gray_rgb;
    }

    if (persp_shift == 0) {
        int32_t cur_u = 0, cur_v = 0;
        if (rp.has_tex) {
            cur_u = L->u + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(du) * pre_x_q4) >> 4) : 0);
            cur_v = L->v + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(dv) * pre_x_q4) >> 4) : 0);
        }
        ChunkUVZ st { rem, cur_z, dz, cur_u, du, cur_v, dv };
        emit_chunk(rp, fb_row, zb_row, x_start, st, rgb);
        return;
    }

    /* Quake-style 16/32-pixel perspective-correct subspans (division-free via CLZ + Newton-Raphson) */
    int64_t cur_uq = L->uq + ((pre_x_q4 > 0) ? ((duq * pre_x_q4) >> 4) : 0);
    int64_t cur_vq = L->vq + ((pre_x_q4 > 0) ? ((dvq * pre_x_q4) >> 4) : 0);
    int32_t cur_q24 = L->q24 + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(dq24) * pre_x_q4) >> 4) : 0);

    int32_t u0, v0;
    eval_persp_uv(cur_uq, cur_vq, cur_q24, u0, v0);

    int32_t x = x_start;
    const int32_t step = 1 << persp_shift;
    const int64_t duq_s = duq << persp_shift;
    const int64_t dvq_s = dvq << persp_shift;
    const int32_t dq24_s = dq24 << persp_shift;
    while (rem >= step) {
        cur_uq += duq_s;
        cur_vq += dvq_s;
        cur_q24 += dq24_s;
        int32_t u1, v1;
        eval_persp_uv(cur_uq, cur_vq, cur_q24, u1, v1);
        int32_t du_diff = u1 - u0;
        int32_t dv_diff = v1 - v0;
        int32_t du_sub = (du_diff >= 0) ? (du_diff >> persp_shift) : -((-du_diff) >> persp_shift);
        int32_t dv_sub = (dv_diff >= 0) ? (dv_diff >> persp_shift) : -((-dv_diff) >> persp_shift);
        ChunkUVZ st { step, cur_z, dz, u0, du_sub, v0, dv_sub };
        emit_chunk(rp, fb_row, zb_row, x, st, rgb);
        u0 = u1;
        v0 = v1;
        x += step;
        rem -= step;
        cur_z += dz << persp_shift;
        if (!rgb.flat_rgb) {
            rgb.r += dr << persp_shift;
            if (!rgb.gray_rgb) {
                rgb.g += dg << persp_shift;
                rgb.b += db << persp_shift;
            }
        }
    }
    if (rem > 0) {
        cur_uq += duq * rem;
        cur_vq += dvq * rem;
        cur_q24 += dq24 * rem;
        int32_t u1, v1;
        eval_persp_uv(cur_uq, cur_vq, cur_q24, u1, v1);
        uint32_t inv_rem = g_rcp_q20[rem];
        int32_t du_sub = mul_rcp20(static_cast<int64_t>(u1) - static_cast<int64_t>(u0), inv_rem);
        int32_t dv_sub = mul_rcp20(static_cast<int64_t>(v1) - static_cast<int64_t>(v0), inv_rem);
        ChunkUVZ st { rem, cur_z, dz, u0, du_sub, v0, dv_sub };
        emit_chunk(rp, fb_row, zb_row, x, st, rgb);
    }
}

inline int32_t calc_norm_q(int64_t w, int shift, int lshift) {
    int64_t wn = (shift > 0) ? (w >> shift) : (w << lshift);
    if (wn < 16384LL) wn = 16384LL;
    if (wn >= (1LL << 30)) return 1;
    uint32_t w32 = static_cast<uint32_t>(wn);
    int lz = __builtin_clz(w32);
    uint32_t qn = (lz >= 16) ? (w32 << (lz - 16)) : (w32 >> (16 - lz));
    uint32_t x0 = g_inv_q15[(qn - 32768u) >> 7];
    uint32_t two_m = (1u << 31) - qn * x0;
    uint32_t inv_qn = static_cast<uint32_t>((static_cast<uint64_t>(x0) * two_m) >> 30);
    int rsh = 16 - lz;
    uint32_t q = (rsh >= 0) ? (inv_qn >> rsh) : (inv_qn << (-rsh));
    if (q < 1u) q = 1u;
    if (q > 65536u) q = 65536u;
    return static_cast<int32_t>(q);
}

void raster_triangle(const RasterParams &rp, int32_t cy0, int32_t cy1,
                     ScreenVert v0, ScreenVert v1, ScreenVert v2) {
    if (v0.sy_q4 > v1.sy_q4) { ScreenVert t = v0; v0 = v1; v1 = t; }
    if (v1.sy_q4 > v2.sy_q4) { ScreenVert t = v1; v1 = v2; v2 = t; }
    if (v0.sy_q4 > v1.sy_q4) { ScreenVert t = v0; v0 = v1; v1 = t; }

    int32_t total_h_q4 = v2.sy_q4 - v0.sy_q4;
    if (total_h_q4 <= 0) return;

    int32_t y_top = ceil_pixel_center_q4(v0.sy_q4);
    int32_t y_mid = ceil_pixel_center_q4(v1.sy_q4);
    int32_t y_bot = ceil_pixel_center_q4(v2.sy_q4);

    int32_t y_start = y_top < cy0 ? cy0 : y_top;
    int32_t y_end = y_bot > cy1 ? cy1 : y_bot;
    if (y_start >= y_end) return;

    int64_t w_min = v0.w;
    if (v1.w < w_min) w_min = v1.w;
    if (v2.w < w_min) w_min = v2.w;
    int64_t w_max = v0.w;
    if (v1.w > w_max) w_max = v1.w;
    if (v2.w > w_max) w_max = v2.w;

    int32_t sx_min = v0.sx_q4, sx_max = v0.sx_q4;
    if (v1.sx_q4 < sx_min) sx_min = v1.sx_q4; else if (v1.sx_q4 > sx_max) sx_max = v1.sx_q4;
    if (v2.sx_q4 < sx_min) sx_min = v2.sx_q4; else if (v2.sx_q4 > sx_max) sx_max = v2.sx_q4;
    int32_t tri_w_q4 = sx_max - sx_min;

    int32_t persp_shift = 0;
    if (rp.has_tex && (w_min > 0) &&
        (total_h_q4 > (12 << 4) || tri_w_q4 > (12 << 4)) &&
        ((w_max - w_min) > (w_min >> 3))) {
        /* Steep depth gradients (>= 2x) use 16px subspans; moderate slopes use 32px subspans */
        persp_shift = (w_max >= (w_min << 1)) ? 4 : 5;
    }
    bool persp = (persp_shift != 0);
    if (persp) {
        int shift = 0;
        int64_t wm = w_min;
        while (wm >= 32768LL) { wm >>= 1; shift++; }
        int lshift = 0;
        while (wm < 16384LL) { wm <<= 1; lshift++; }

        int32_t q0 = calc_norm_q(v0.w, shift, lshift);
        int32_t q1 = calc_norm_q(v1.w, shift, lshift);
        int32_t q2 = calc_norm_q(v2.w, shift, lshift);

        v0.q24 = q0 << 8;
        v0.uq = (static_cast<int64_t>(v0.u_q16) * q0) >> 8;
        v0.vq = (static_cast<int64_t>(v0.v_q16) * q0) >> 8;

        v1.q24 = q1 << 8;
        v1.uq = (static_cast<int64_t>(v1.u_q16) * q1) >> 8;
        v1.vq = (static_cast<int64_t>(v1.v_q16) * q1) >> 8;

        v2.q24 = q2 << 8;
        v2.uq = (static_cast<int64_t>(v2.u_q16) * q2) >> 8;
        v2.vq = (static_cast<int64_t>(v2.v_q16) * q2) >> 8;
    }

    TriGrads tg;
    tg.flat_rgb = !rp.need_rgb ||
                  (v0.r == v1.r && v1.r == v2.r &&
                   v0.g == v1.g && v1.g == v2.g &&
                   v0.b == v1.b && v1.b == v2.b);
    tg.gray_rgb = (!rp.need_rgb) ||
                  (v0.r == v0.g && v0.r == v0.b &&
                   v1.r == v1.g && v1.r == v1.b &&
                   v2.r == v2.g && v2.r == v2.b);
    tg.dz = tg.du = tg.dv = tg.dq24 = tg.dr = tg.dg = tg.db = 0;
    tg.duq = tg.dvq = 0;
    tg.valid = false;

    int64_t dx1 = static_cast<int64_t>(v1.sx_q4) - v0.sx_q4;
    int64_t dy1 = static_cast<int64_t>(v1.sy_q4) - v0.sy_q4;
    int64_t dx2 = static_cast<int64_t>(v2.sx_q4) - v0.sx_q4;
    int64_t dy2 = static_cast<int64_t>(v2.sy_q4) - v0.sy_q4;
    int64_t area_q8 = dx1 * dy2 - dx2 * dy1;
    int64_t abs_area = (area_q8 >= 0) ? area_q8 : -area_q8;

    if (abs_area >= 64LL && abs_area <= 0x3FFFFFFFLL) {
        int a_lz;
        uint32_t inv_a = rcp_q30(static_cast<uint32_t>(abs_area), a_lz);
        int64_t s = (area_q8 > 0) ? 1LL : -1LL;
        int64_t dy1s = dy1 * s;
        int64_t dy2s = dy2 * s;
        if (rp.fast_path != 3) {
            int64_t num_z = static_cast<int64_t>(v1.z16 - v0.z16) * dy2s -
                            static_cast<int64_t>(v2.z16 - v0.z16) * dy1s;
            tg.dz = static_cast<int32_t>(mul_rcp_q30_sh_s64(num_z, 12, inv_a, a_lz));
        }
        if (persp) {
            int64_t num_uq = (v1.uq - v0.uq) * dy2s - (v2.uq - v0.uq) * dy1s;
            int64_t num_vq = (v1.vq - v0.vq) * dy2s - (v2.vq - v0.vq) * dy1s;
            int64_t num_q = static_cast<int64_t>(v1.q24 - v0.q24) * dy2s -
                            static_cast<int64_t>(v2.q24 - v0.q24) * dy1s;
            tg.duq = mul_rcp_q30_sh_s64(num_uq, 4, inv_a, a_lz);
            tg.dvq = mul_rcp_q30_sh_s64(num_vq, 4, inv_a, a_lz);
            tg.dq24 = static_cast<int32_t>(mul_rcp_q30_sh_s64(num_q, 4, inv_a, a_lz));
        } else if (rp.has_tex) {
            int64_t num_u = static_cast<int64_t>(v1.u_q16 - v0.u_q16) * dy2s -
                            static_cast<int64_t>(v2.u_q16 - v0.u_q16) * dy1s;
            int64_t num_v = static_cast<int64_t>(v1.v_q16 - v0.v_q16) * dy2s -
                            static_cast<int64_t>(v2.v_q16 - v0.v_q16) * dy1s;
            tg.du = static_cast<int32_t>(mul_rcp_q30_sh_s64(num_u, 4, inv_a, a_lz));
            tg.dv = static_cast<int32_t>(mul_rcp_q30_sh_s64(num_v, 4, inv_a, a_lz));
        }
        if (!tg.flat_rgb) {
            int64_t num_r = static_cast<int64_t>(static_cast<int32_t>(v1.r) - v0.r) * dy2s -
                            static_cast<int64_t>(static_cast<int32_t>(v2.r) - v0.r) * dy1s;
            tg.dr = static_cast<int32_t>(mul_rcp_q30_sh_s64(num_r, 12, inv_a, a_lz));
            if (tg.gray_rgb) {
                tg.dg = tg.dr;
                tg.db = tg.dr;
            } else {
                int64_t num_g = static_cast<int64_t>(static_cast<int32_t>(v1.g) - v0.g) * dy2s -
                                static_cast<int64_t>(static_cast<int32_t>(v2.g) - v0.g) * dy1s;
                int64_t num_b = static_cast<int64_t>(static_cast<int32_t>(v1.b) - v0.b) * dy2s -
                                static_cast<int64_t>(static_cast<int32_t>(v2.b) - v0.b) * dy1s;
                tg.dg = static_cast<int32_t>(mul_rcp_q30_sh_s64(num_g, 12, inv_a, a_lz));
                tg.db = static_cast<int32_t>(mul_rcp_q30_sh_s64(num_b, 12, inv_a, a_lz));
            }
        }
        tg.valid = true;
    }

    EdgeDDA long_edge;
    edge_init(long_edge, v0, v2, total_h_q4, y_start, rp.has_tex, persp, rp.need_rgb);

    int32_t h1_q4 = v1.sy_q4 - v0.sy_q4;
    int32_t h2_q4 = v2.sy_q4 - v1.sy_q4;
    bool ran_upper = false;
    int32_t y_hi_end = y_mid < y_end ? y_mid : y_end;

    if (h1_q4 > 0 && y_start < y_hi_end) {
        EdgeDDA upper_edge;
        edge_init(upper_edge, v0, v1, h1_q4, y_start, rp.has_tex, persp, rp.need_rgb);
        for (int32_t y = y_start; y < y_hi_end; y++) {
            raster_span(rp, y, persp_shift, tg, long_edge, upper_edge);
            edge_step(long_edge, rp.has_tex, persp, rp.need_rgb);
            edge_step(upper_edge, rp.has_tex, persp, rp.need_rgb);
        }
        ran_upper = true;
    }

    int32_t y_lo_start = (y_start > y_mid) ? y_start : y_mid;
    if (h2_q4 > 0 && y_lo_start < y_end) {
        EdgeDDA lower_edge;
        edge_init(lower_edge, v1, v2, h2_q4, y_lo_start, rp.has_tex, persp, rp.need_rgb);
        int32_t adv = y_lo_start - y_start;
        if (!ran_upper && adv > 0) {
            edge_advance(long_edge, adv, rp.has_tex, persp, rp.need_rgb);
        }
        for (int32_t y = y_lo_start; y < y_end; y++) {
            raster_span(rp, y, persp_shift, tg, long_edge, lower_edge);
            edge_step(long_edge, rp.has_tex, persp, rp.need_rgb);
            edge_step(lower_edge, rp.has_tex, persp, rp.need_rgb);
        }
    }
}

struct TransformCtx {
    const int32_t *mvp;
    const int32_t *pos;
    const int32_t *uv;
    const uint32_t *col;
    const int16_t *nrm;
    int32_t half_w, half_h;
    int32_t cx, cy;
    int32_t cx0_q4, cx1_q4, cy0_q4, cy1_q4;
    int32_t tex_w, tex_h;
    int64_t w_near;
    bool has_uv;
    bool need_vcolor;
    bool do_light;
    int32_t ldx, ldy, ldz;
    int32_t ar, ag, ab;
    int32_t dr, dg, db;
};

inline void project_clip_to_screen(const TransformCtx &tc, Vec4 c, ScreenVert &sv) {
    sv.w = c.w;
    sv.uq = sv.vq = 0;
    sv.q24 = 0;
    while (c.w > 0x3FFFFFFFLL) {
        c.x >>= 1; c.y >>= 1; c.z >>= 1; c.w >>= 1;
    }
    int lz;
    uint32_t inv_w = rcp_q30(static_cast<uint32_t>(c.w), lz);
    int rshift = 45 - lz;

    int64_t ndc_x = (c.x * static_cast<int64_t>(inv_w)) >> rshift;
    int64_t ndc_y = (c.y * static_cast<int64_t>(inv_w)) >> rshift;
    int64_t ndc_z = (c.z * static_cast<int64_t>(inv_w)) >> rshift;

    int64_t sx_q4 = (static_cast<int64_t>(tc.cx) << 4) + ((ndc_x * tc.half_w + 2048LL) >> 12);
    int64_t sy_q4 = (static_cast<int64_t>(tc.cy) << 4) - ((ndc_y * tc.half_h + 2048LL) >> 12);
    if (sx_q4 < -262144LL) sx_q4 = -262144LL; else if (sx_q4 > 262144LL) sx_q4 = 262144LL;
    if (sy_q4 < -262144LL) sy_q4 = -262144LL; else if (sy_q4 > 262144LL) sy_q4 = 262144LL;
    sv.sx_q4 = static_cast<int32_t>(sx_q4);
    sv.sy_q4 = static_cast<int32_t>(sy_q4);

    int64_t depth = (ndc_z + Q16_ONE) >> 1; /* 0..Q16_ONE */
    if (depth < 16) depth = 16;
    if (depth > 65519) depth = 65519;
    sv.z16 = static_cast<int32_t>(depth);
    sv.clipped = 0;

    uint8_t oc = 0u;
    if (sv.sx_q4 < tc.cx0_q4) oc |= 1u;
    else if (sv.sx_q4 >= tc.cx1_q4) oc |= 2u;
    if (sv.sy_q4 < tc.cy0_q4) oc |= 4u;
    else if (sv.sy_q4 >= tc.cy1_q4) oc |= 8u;
    sv.outcode = oc;
}

inline void fill_vert_attrs(const TransformCtx &tc, uint16_t vi,
                            int32_t &out_u, int32_t &out_v,
                            uint8_t &out_r, uint8_t &out_g, uint8_t &out_b) {
    if (tc.has_uv) {
        out_u = tc.uv[static_cast<size_t>(vi) * 2u + 0u] * tc.tex_w;
        out_v = tc.uv[static_cast<size_t>(vi) * 2u + 1u] * tc.tex_h;
    } else {
        out_u = 0;
        out_v = 0;
    }

    if (tc.need_vcolor) {
        uint8_t vr = 255, vg = 255, vb = 255;
        if (tc.col) {
            uint32_t vc = tc.col[vi];
            vr = static_cast<uint8_t>((vc >> 16) & 0xFFu);
            vg = static_cast<uint8_t>((vc >> 8) & 0xFFu);
            vb = static_cast<uint8_t>(vc & 0xFFu);
        }
        if (tc.do_light) {
            const int16_t *np = tc.nrm + static_cast<size_t>(vi) * 3u;
            int32_t nx = static_cast<int32_t>(np[0]);
            int32_t ny = static_cast<int32_t>(np[1]);
            int32_t nz = static_cast<int32_t>(np[2]);
            int32_t dot = static_cast<int32_t>(
                (static_cast<int64_t>(nx) * tc.ldx +
                 static_cast<int64_t>(ny) * tc.ldy +
                 static_cast<int64_t>(nz) * tc.ldz) >> 20);
            if (dot < 0) dot = 0;
            if (dot > 255) dot = 255;
            int32_t lr = tc.ar + ((tc.dr * dot) >> 8);
            int32_t lg = tc.ag + ((tc.dg * dot) >> 8);
            int32_t lb = tc.ab + ((tc.db * dot) >> 8);
            if (lr > 255) lr = 255;
            if (lg > 255) lg = 255;
            if (lb > 255) lb = 255;
            vr = static_cast<uint8_t>((vr * lr) >> 8);
            vg = static_cast<uint8_t>((vg * lg) >> 8);
            vb = static_cast<uint8_t>((vb * lb) >> 8);
        }
        out_r = vr; out_g = vg; out_b = vb;
    } else {
        out_r = out_g = out_b = 255;
    }
}

inline ScreenVert transform_vertex(const TransformCtx &tc, uint16_t vi) {
    ScreenVert sv;
    const int32_t *p = tc.pos + static_cast<size_t>(vi) * 3u;
    Vec4 c = mat4_xform(tc.mvp, p[0], p[1], p[2]);
    if (c.w < tc.w_near) {
        sv.clipped = 1;
        sv.outcode = 0u;
        sv.w = sv.uq = sv.vq = 0;
        sv.q24 = 0;
        sv.sx_q4 = sv.sy_q4 = sv.z16 = sv.u_q16 = sv.v_q16 = 0;
        sv.r = sv.g = sv.b = 255;
        return sv;
    }
    project_clip_to_screen(tc, c, sv);
    fill_vert_attrs(tc, vi, sv.u_q16, sv.v_q16, sv.r, sv.g, sv.b);
    return sv;
}

inline void emit_screen_triangle(const RasterParams &rp, int32_t cy0, int32_t cy1,
                                 int32_t cx0, int32_t cx1, int32_t cull_mode,
                                 const ScreenVert &v0, const ScreenVert &v1, const ScreenVert &v2) {
    int64_t cross = static_cast<int64_t>(v1.sx_q4 - v0.sx_q4) * (v2.sy_q4 - v0.sy_q4) -
                    static_cast<int64_t>(v1.sy_q4 - v0.sy_q4) * (v2.sx_q4 - v0.sx_q4);
    if (cull_mode == MIDP_3D_CULL_BACK && cross >= 0) return;
    if (cull_mode == MIDP_3D_CULL_FRONT && cross <= 0) return;
    if (cross == 0) return;

    int32_t min_x = v0.sx_q4, max_x = v0.sx_q4;
    if (v1.sx_q4 < min_x) min_x = v1.sx_q4; else if (v1.sx_q4 > max_x) max_x = v1.sx_q4;
    if (v2.sx_q4 < min_x) min_x = v2.sx_q4; else if (v2.sx_q4 > max_x) max_x = v2.sx_q4;
    if (max_x < (cx0 << 4) || min_x >= (cx1 << 4)) return;

    int32_t min_y = v0.sy_q4, max_y = v0.sy_q4;
    if (v1.sy_q4 < min_y) min_y = v1.sy_q4; else if (v1.sy_q4 > max_y) max_y = v1.sy_q4;
    if (v2.sy_q4 < min_y) min_y = v2.sy_q4; else if (v2.sy_q4 > max_y) max_y = v2.sy_q4;
    if (max_y < (cy0 << 4) || min_y >= (cy1 << 4)) return;

    raster_triangle(rp, cy0, cy1, v0, v1, v2);
}

void clip_and_raster_near(const TransformCtx &tc, const RasterParams &rp,
                          int32_t cy0, int32_t cy1, int32_t cx0, int32_t cx1,
                          int32_t cull_mode, uint16_t i0, uint16_t i1, uint16_t i2) {
    uint16_t idx[3] = { i0, i1, i2 };
    ClipVert in_v[3];
    for (int k = 0; k < 3; k++) {
        const int32_t *p = tc.pos + static_cast<size_t>(idx[k]) * 3u;
        in_v[k].c = mat4_xform(tc.mvp, p[0], p[1], p[2]);
        fill_vert_attrs(tc, idx[k], in_v[k].u_q16, in_v[k].v_q16, in_v[k].r, in_v[k].g, in_v[k].b);
    }

    ClipVert out_v[4];
    int out_cnt = 0;
    const int64_t wn = tc.w_near;
    for (int k = 0; k < 3; k++) {
        const ClipVert &a = in_v[k];
        const ClipVert &b = in_v[(k + 1) % 3];
        bool in_a = (a.c.w >= wn);
        bool in_b = (b.c.w >= wn);
        if (in_a) {
            out_v[out_cnt++] = a;
        }
        if (in_a != in_b) {
            int64_t num = wn - a.c.w;
            int64_t denom = b.c.w - a.c.w;
            if (denom < 0) { num = -num; denom = -denom; }
            while (num > 0x7FFFFFFFFFLL) { num >>= 1; denom >>= 1; }
            int64_t t_q24 = (denom > 0) ? ((num << 24) / denom) : 0;
            if (t_q24 < 0) t_q24 = 0;
            if (t_q24 > (1LL << 24)) t_q24 = (1LL << 24);

            ClipVert iv;
            iv.c.x = a.c.x + (((b.c.x - a.c.x) * t_q24) >> 24);
            iv.c.y = a.c.y + (((b.c.y - a.c.y) * t_q24) >> 24);
            iv.c.z = a.c.z + (((b.c.z - a.c.z) * t_q24) >> 24);
            iv.c.w = wn;
            iv.u_q16 = a.u_q16 + static_cast<int32_t>((static_cast<int64_t>(b.u_q16 - a.u_q16) * t_q24) >> 24);
            iv.v_q16 = a.v_q16 + static_cast<int32_t>((static_cast<int64_t>(b.v_q16 - a.v_q16) * t_q24) >> 24);
            iv.r = static_cast<uint8_t>(a.r + (((static_cast<int64_t>(b.r) - a.r) * t_q24) >> 24));
            iv.g = static_cast<uint8_t>(a.g + (((static_cast<int64_t>(b.g) - a.g) * t_q24) >> 24));
            iv.b = static_cast<uint8_t>(a.b + (((static_cast<int64_t>(b.b) - a.b) * t_q24) >> 24));
            out_v[out_cnt++] = iv;
        }
    }
    if (out_cnt < 3) return;

    ScreenVert sv[4];
    for (int k = 0; k < out_cnt; k++) {
        project_clip_to_screen(tc, out_v[k].c, sv[k]);
        sv[k].u_q16 = out_v[k].u_q16;
        sv[k].v_q16 = out_v[k].v_q16;
        sv[k].r = out_v[k].r;
        sv[k].g = out_v[k].g;
        sv[k].b = out_v[k].b;
    }
    emit_screen_triangle(rp, cy0, cy1, cx0, cx1, cull_mode, sv[0], sv[1], sv[2]);
    if (out_cnt == 4) {
        emit_screen_triangle(rp, cy0, cy1, cx0, cx1, cull_mode, sv[0], sv[2], sv[3]);
    }
}

static inline uint32_t isqrt64(uint64_t n) {
    if (n == 0u) return 0u;
    int32_t shift = (63 - __builtin_clzll(n)) & ~1;
    uint64_t bit = 1ULL << shift;
    uint64_t res = 0u;
    while (bit != 0u) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return static_cast<uint32_t>(res);
}

/* Angle in [0..65536) = [0..2*PI). Output in Q16.16 [-65536..+65536]. */
static inline int32_t fast_sin_q16(int32_t angle_65536) {
    uint16_t a = static_cast<uint16_t>(angle_65536);
    if (a >= 16384u && a < 49152u) {
        a = static_cast<uint16_t>(32768u - a);
    }
    int32_t t = static_cast<int16_t>(a);
    int64_t u2 = (static_cast<int64_t>(t) * t) >> 14;
    int64_t p = -297;
    p = 5223 + ((p * u2) >> 14);
    p = -42334 + ((p * u2) >> 14);
    p = 102944 + ((p * u2) >> 14);
    return static_cast<int32_t>((p * t) >> 14);
}

static inline int32_t fast_cos_q16(int32_t angle_65536) {
    return fast_sin_q16(angle_65536 + 16384);
}

static inline int32_t shl_s32(int32_t v, int32_t sh) {
    return static_cast<int32_t>(static_cast<uint32_t>(v) << sh);
}

static inline void sample_vec3_track(
    const int16_t *td, int32_t off, int32_t cnt, int32_t frame_q16, int32_t shift_out,
    int32_t &ox, int32_t &oy, int32_t &oz) {
    if (cnt <= 0) {
        ox = oy = oz = 0;
        return;
    }
    const int16_t *p = td + off;
    int64_t fq = frame_q16;
    int32_t last = cnt - 1;
    int64_t klast_q16 = static_cast<int64_t>(static_cast<uint16_t>(p[last * 4])) << 16;
    if (cnt == 1 || fq >= klast_q16) {
        ox = shl_s32(p[last * 4 + 1], shift_out);
        oy = shl_s32(p[last * 4 + 2], shift_out);
        oz = shl_s32(p[last * 4 + 3], shift_out);
        return;
    }
    int64_t kfirst_q16 = static_cast<int64_t>(static_cast<uint16_t>(p[0])) << 16;
    if (fq <= kfirst_q16) {
        ox = shl_s32(p[1], shift_out);
        oy = shl_s32(p[2], shift_out);
        oz = shl_s32(p[3], shift_out);
        return;
    }
    for (int32_t i = last - 1; i >= 0; i--) {
        int32_t k0 = static_cast<int32_t>(static_cast<uint16_t>(p[i * 4]));
        int64_t k0_q16 = static_cast<int64_t>(k0) << 16;
        if (k0_q16 > fq) continue;
        int32_t x0 = p[i * 4 + 1];
        int32_t y0 = p[i * 4 + 2];
        int32_t z0 = p[i * 4 + 3];
        if (k0_q16 == fq) {
            ox = shl_s32(x0, shift_out);
            oy = shl_s32(y0, shift_out);
            oz = shl_s32(z0, shift_out);
            return;
        }
        int32_t k1 = static_cast<int32_t>(static_cast<uint16_t>(p[(i + 1) * 4]));
        int32_t x1 = p[(i + 1) * 4 + 1];
        int32_t y1 = p[(i + 1) * 4 + 2];
        int32_t z1 = p[(i + 1) * 4 + 3];
        int32_t dk = k1 - k0;
        if (dk <= 0) {
            ox = shl_s32(x0, shift_out);
            oy = shl_s32(y0, shift_out);
            oz = shl_s32(z0, shift_out);
            return;
        }
        int32_t t_q16 = (dk == 1) ? static_cast<int32_t>(fq - k0_q16)
                                  : static_cast<int32_t>((fq - k0_q16) / dk);
        int32_t rsh = 16 - shift_out;
        ox = shl_s32(x0, shift_out) + static_cast<int32_t>((static_cast<int64_t>(x1 - x0) * t_q16) >> rsh);
        oy = shl_s32(y0, shift_out) + static_cast<int32_t>((static_cast<int64_t>(y1 - y0) * t_q16) >> rsh);
        oz = shl_s32(z0, shift_out) + static_cast<int32_t>((static_cast<int64_t>(z1 - z0) * t_q16) >> rsh);
        return;
    }
    ox = oy = oz = 0;
}

/* Output in 65536 = 2*PI units (raw MTRA 4096 = 2*PI shifted << 4). */
static inline int32_t sample_roll_track(
    const int16_t *td, int32_t off, int32_t cnt, int32_t frame_q16) {
    if (cnt <= 0) return 0;
    const int16_t *p = td + off;
    int64_t fq = frame_q16;
    int32_t last = cnt - 1;
    int64_t klast_q16 = static_cast<int64_t>(static_cast<uint16_t>(p[last * 2])) << 16;
    if (cnt == 1 || fq >= klast_q16) {
        return shl_s32(p[last * 2 + 1], 4);
    }
    int64_t kfirst_q16 = static_cast<int64_t>(static_cast<uint16_t>(p[0])) << 16;
    if (fq <= kfirst_q16) {
        return shl_s32(p[1], 4);
    }
    for (int32_t i = last - 1; i >= 0; i--) {
        int32_t k0 = static_cast<int32_t>(static_cast<uint16_t>(p[i * 2]));
        int64_t k0_q16 = static_cast<int64_t>(k0) << 16;
        if (k0_q16 > fq) continue;
        int32_t a0 = p[i * 2 + 1];
        if (k0_q16 == fq) return shl_s32(a0, 4);
        int32_t k1 = static_cast<int32_t>(static_cast<uint16_t>(p[(i + 1) * 2]));
        int32_t a1 = p[(i + 1) * 2 + 1];
        int32_t dk = k1 - k0;
        if (dk <= 0) return shl_s32(a0, 4);
        int32_t t_q16 = (dk == 1) ? static_cast<int32_t>(fq - k0_q16)
                                  : static_cast<int32_t>((fq - k0_q16) / dk);
        return shl_s32(a0, 4) + static_cast<int32_t>((static_cast<int64_t>(a1 - a0) * t_q16) >> 12);
    }
    return 0;
}

static inline void set_identity_412(int32_t *m) {
    m[0] = 4096; m[1] = 0;    m[2]  = 0;    m[3]  = 0;
    m[4] = 0;    m[5] = 4096; m[6]  = 0;    m[7]  = 0;
    m[8] = 0;    m[9] = 0;    m[10] = 4096; m[11] = 0;
}

static inline bool is_identity_412(const int32_t *m) {
    return m[0] == 4096 && m[1] == 0    && m[2]  == 0    && m[3]  == 0
        && m[4] == 0    && m[5] == 4096 && m[6]  == 0    && m[7]  == 0
        && m[8] == 0    && m[9] == 0    && m[10] == 4096 && m[11] == 0;
}

static inline void mul_mat_412(const int32_t *a, const int32_t *b, int32_t *dst) {
    int64_t a00 = a[0], a01 = a[1], a02 = a[2],  a03 = a[3];
    int64_t a10 = a[4], a11 = a[5], a12 = a[6],  a13 = a[7];
    int64_t a20 = a[8], a21 = a[9], a22 = a[10], a23 = a[11];
    int64_t b00 = b[0], b01 = b[1], b02 = b[2],  b03 = b[3];
    int64_t b10 = b[4], b11 = b[5], b12 = b[6],  b13 = b[7];
    int64_t b20 = b[8], b21 = b[9], b22 = b[10], b23 = b[11];

    dst[0]  = static_cast<int32_t>((a00 * b00 + a01 * b10 + a02 * b20) >> 12);
    dst[1]  = static_cast<int32_t>((a00 * b01 + a01 * b11 + a02 * b21) >> 12);
    dst[2]  = static_cast<int32_t>((a00 * b02 + a01 * b12 + a02 * b22) >> 12);
    dst[3]  = static_cast<int32_t>(((a00 * b03 + a01 * b13 + a02 * b23) >> 12) + a03);

    dst[4]  = static_cast<int32_t>((a10 * b00 + a11 * b10 + a12 * b20) >> 12);
    dst[5]  = static_cast<int32_t>((a10 * b01 + a11 * b11 + a12 * b21) >> 12);
    dst[6]  = static_cast<int32_t>((a10 * b02 + a11 * b12 + a12 * b22) >> 12);
    dst[7]  = static_cast<int32_t>(((a10 * b03 + a11 * b13 + a12 * b23) >> 12) + a13);

    dst[8]  = static_cast<int32_t>((a20 * b00 + a21 * b10 + a22 * b20) >> 12);
    dst[9]  = static_cast<int32_t>((a20 * b01 + a21 * b11 + a22 * b21) >> 12);
    dst[10] = static_cast<int32_t>((a20 * b02 + a21 * b12 + a22 * b22) >> 12);
    dst[11] = static_cast<int32_t>(((a20 * b03 + a21 * b13 + a22 * b23) >> 12) + a23);
}

static inline int32_t clamp_q14(int32_t v) {
    if (v > 16384) return 16384;
    if (v < -16384) return -16384;
    return v;
}

static inline void flatten_mascot_buf(
    const int32_t *w, const int16_t *wn, int32_t num_verts,
    const int32_t *tri_v, int32_t vert_count, int32_t *pos_q16, int16_t *norms_q14) {
    if (!tri_v || vert_count <= 0 || !pos_q16) return;
    if (norms_q14 && wn) {
        for (int32_t i = 0; i < vert_count; i++) {
            int32_t vi = tri_v[i];
            if (static_cast<uint32_t>(vi) >= static_cast<uint32_t>(num_verts)) continue;
            const int32_t s3 = vi * 3;
            const int32_t d3 = i * 3;
            pos_q16[d3]     = shl_s32(w[s3],     16);
            pos_q16[d3 + 1] = shl_s32(w[s3 + 1], 16);
            pos_q16[d3 + 2] = shl_s32(w[s3 + 2], 16);
            norms_q14[d3]     = wn[s3];
            norms_q14[d3 + 1] = wn[s3 + 1];
            norms_q14[d3 + 2] = wn[s3 + 2];
        }
    } else {
        for (int32_t i = 0; i < vert_count; i++) {
            int32_t vi = tri_v[i];
            if (static_cast<uint32_t>(vi) >= static_cast<uint32_t>(num_verts)) continue;
            const int32_t s3 = vi * 3;
            const int32_t d3 = i * 3;
            pos_q16[d3]     = shl_s32(w[s3],     16);
            pos_q16[d3 + 1] = shl_s32(w[s3 + 1], 16);
            pos_q16[d3 + 2] = shl_s32(w[s3 + 2], 16);
        }
    }
}

} // namespace

extern "C" {

void midp_3d_bind_target(int32_t img_handle, int32_t clear_color_flag,
                         int32_t clear_depth_flag, uint32_t bg_argb) {
    ensure_rcp_lut();
    MidpImage *dst = midp_image_slot_mut(img_handle);
    if (!dst || !dst->rgb565) return;
    bool prof = midp_profile_enabled();
    uint32_t t0 = prof ? midp_plat_ticks_ms() : 0u;
    g_ctx.target_handle = img_handle;
    ensure_zbuf(dst->width, dst->height);

    if (clear_color_flag) {
        uint16_t c565 = midp_argb_to_565(bg_argb);
        size_t n = static_cast<size_t>(dst->width) * static_cast<size_t>(dst->height);
        if (c565 == 0x0000u || c565 == 0xFFFFu) {
            memset(dst->rgb565, static_cast<int>(c565 & 0xFFu), n * sizeof(uint16_t));
        } else {
            uint32_t pair = static_cast<uint32_t>(c565) | (static_cast<uint32_t>(c565) << 16);
            uint32_t *p32 = reinterpret_cast<uint32_t *>(dst->rgb565);
            size_t n2 = n >> 1;
            for (size_t i = 0; i < n2; i++) p32[i] = pair;
            if (n & 1u) dst->rgb565[n - 1] = c565;
        }
    }
    if (clear_depth_flag && g_ctx.zbuf) {
        size_t n = static_cast<size_t>(g_ctx.zbuf_w) * static_cast<size_t>(g_ctx.zbuf_h);
        memset(g_ctx.zbuf, 0xFF, n * sizeof(uint16_t));
    }
    if (prof) {
        midp_profile_add_3d(midp_plat_ticks_ms() - t0, 0u, 0u);
    }
}

void midp_3d_draw_background(int32_t img_handle, uint32_t bg_argb,
                             int32_t mode_x, int32_t mode_y,
                             int32_t crop_x, int32_t crop_y, int32_t crop_w, int32_t crop_h) {
    MidpImage *dst = midp_image_slot_mut(g_ctx.target_handle);
    if (!dst || !dst->rgb565) return;

    int32_t vx0 = g_ctx.vp_x < 0 ? 0 : g_ctx.vp_x;
    int32_t vy0 = g_ctx.vp_y < 0 ? 0 : g_ctx.vp_y;
    int32_t vx1 = (g_ctx.vp_x + g_ctx.vp_w > dst->width) ? dst->width : (g_ctx.vp_x + g_ctx.vp_w);
    int32_t vy1 = (g_ctx.vp_y + g_ctx.vp_h > dst->height) ? dst->height : (g_ctx.vp_y + g_ctx.vp_h);
    if (vx0 >= vx1 || vy0 >= vy1) return;

    bool prof = midp_profile_enabled();
    uint32_t t0 = prof ? midp_plat_ticks_ms() : 0u;

    uint16_t bg_c565 = midp_argb_to_565(bg_argb);
    const MidpImage *src = (img_handle > 0) ? midp_image_get(img_handle) : nullptr;
    int32_t span = vx1 - vx0;
    if (!src || !src->rgb565 || src->width <= 0 || src->height <= 0 || crop_w <= 0 || crop_h <= 0) {
        for (int32_t dy = vy0; dy < vy1; dy++) {
            uint16_t *row = dst->rgb565 + static_cast<size_t>(dy) * static_cast<size_t>(dst->width) + vx0;
            fill_span_565(row, span, bg_c565);
        }
        if (prof) midp_profile_add_3d(midp_plat_ticks_ms() - t0, 0u, 0u);
        return;
    }

    int32_t vp_w = g_ctx.vp_w > 0 ? g_ctx.vp_w : 1;
    int32_t vp_h = g_ctx.vp_h > 0 ? g_ctx.vp_h : 1;
    const int32_t REPEAT_MODE = 33;

    /* Fast path: 1:1 unscaled opaque background copy (scrolling/repeating or border-filled via memcpy) */
    if (!src->alpha && crop_w == vp_w && crop_h == vp_h) {
        int32_t sx_base = crop_x + (vx0 - g_ctx.vp_x);
        if (mode_x == REPEAT_MODE) {
            sx_base %= src->width;
            if (sx_base < 0) sx_base += src->width;
        }
        for (int32_t dy = vy0; dy < vy1; dy++) {
            int32_t sy = crop_y + (dy - g_ctx.vp_y);
            if (mode_y == REPEAT_MODE) {
                sy %= src->height;
                if (sy < 0) sy += src->height;
            }
            uint16_t *dst_row = dst->rgb565 + static_cast<size_t>(dy) * static_cast<size_t>(dst->width) + vx0;
            if (sy < 0 || sy >= src->height) {
                fill_span_565(dst_row, span, bg_c565);
                continue;
            }
            const uint16_t *src_row = src->rgb565 + static_cast<size_t>(sy) * static_cast<size_t>(src->width);
            if (mode_x == REPEAT_MODE) {
                int32_t rem = span;
                int32_t sx = sx_base;
                uint16_t *dp = dst_row;
                while (rem > 0) {
                    int32_t chunk = src->width - sx;
                    if (chunk > rem) chunk = rem;
                    memcpy(dp, src_row + sx, static_cast<size_t>(chunk) * sizeof(uint16_t));
                    dp += chunk;
                    rem -= chunk;
                    sx = 0;
                }
            } else {
                int32_t sx0 = sx_base;
                int32_t sx1 = sx0 + span;
                int32_t cl0 = (sx0 < 0) ? 0 : sx0;
                int32_t cl1 = (sx1 > src->width) ? src->width : sx1;
                if (cl0 >= cl1) {
                    fill_span_565(dst_row, span, bg_c565);
                } else {
                    int32_t pre = cl0 - sx0;
                    int32_t mid = cl1 - cl0;
                    int32_t post = sx1 - cl1;
                    if (pre > 0) fill_span_565(dst_row, pre, bg_c565);
                    memcpy(dst_row + pre, src_row + cl0, static_cast<size_t>(mid) * sizeof(uint16_t));
                    if (post > 0) fill_span_565(dst_row + pre + mid, post, bg_c565);
                }
            }
        }
        if (prof) midp_profile_add_3d(midp_plat_ticks_ms() - t0, 0u, 0u);
        return;
    }

    int32_t sx_lut[512];
    bool use_lut = (span <= 512);
    if (use_lut) {
        for (int32_t i = 0; i < span; i++) {
            int32_t dx = vx0 + i;
            int32_t sx = crop_x + static_cast<int32_t>((static_cast<int64_t>(dx - g_ctx.vp_x) * crop_w) / vp_w);
            if (mode_x == REPEAT_MODE) {
                sx %= src->width;
                if (sx < 0) sx += src->width;
            }
            sx_lut[i] = sx;
        }
    }

    for (int32_t dy = vy0; dy < vy1; dy++) {
        int32_t sy = crop_y + static_cast<int32_t>((static_cast<int64_t>(dy - g_ctx.vp_y) * crop_h) / vp_h);
        if (mode_y == REPEAT_MODE) {
            sy %= src->height;
            if (sy < 0) sy += src->height;
        }
        uint16_t *dst_row = dst->rgb565 + static_cast<size_t>(dy) * static_cast<size_t>(dst->width) + vx0;
        if (sy < 0 || sy >= src->height) {
            fill_span_565(dst_row, span, bg_c565);
            continue;
        }
        const uint16_t *src_row = src->rgb565 + static_cast<size_t>(sy) * static_cast<size_t>(src->width);
        const uint8_t *src_a = src->alpha ? (src->alpha + static_cast<size_t>(sy) * static_cast<size_t>(src->width)) : nullptr;
        if (use_lut && !src_a) {
            for (int32_t i = 0; i < span; i++) {
                int32_t sx = sx_lut[i];
                dst_row[i] = (static_cast<uint32_t>(sx) >= static_cast<uint32_t>(src->width)) ? bg_c565 : src_row[sx];
            }
        } else {
            for (int32_t i = 0; i < span; i++) {
                int32_t sx;
                if (use_lut) {
                    sx = sx_lut[i];
                } else {
                    int32_t dx = vx0 + i;
                    sx = crop_x + static_cast<int32_t>((static_cast<int64_t>(dx - g_ctx.vp_x) * crop_w) / vp_w);
                    if (mode_x == REPEAT_MODE) {
                        sx %= src->width;
                        if (sx < 0) sx += src->width;
                    }
                }
                if (sx < 0 || sx >= src->width) {
                    dst_row[i] = bg_c565;
                } else if (!src_a || src_a[sx] >= 252u) {
                    dst_row[i] = src_row[sx];
                } else if (src_a[sx] == 0u) {
                    dst_row[i] = bg_c565;
                } else {
                    dst_row[i] = blend_rgb565_a8(src_row[sx], bg_c565, src_a[sx]);
                }
            }
        }
    }
    if (prof) midp_profile_add_3d(midp_plat_ticks_ms() - t0, 0u, 0u);
}

void midp_3d_set_viewport(int32_t x, int32_t y, int32_t w, int32_t h) {
    g_ctx.vp_x = x;
    g_ctx.vp_y = y;
    g_ctx.vp_w = w > 0 ? w : 1;
    g_ctx.vp_h = h > 0 ? h : 1;
}

void midp_3d_set_camera(void *proj_q16, void *view_q16) {
    if (proj_q16) memcpy(g_ctx.proj, proj_q16, 16 * sizeof(int32_t));
    if (view_q16) memcpy(g_ctx.view, view_q16, 16 * sizeof(int32_t));
}

void midp_3d_set_light(uint32_t ambient_rgb, uint32_t dir_rgb,
                       int32_t dx_q16, int32_t dy_q16, int32_t dz_q16, int32_t enable_lighting) {
    g_ctx.ambient_rgb = ambient_rgb;
    g_ctx.dir_rgb = dir_rgb;
    g_ctx.light_dx = dx_q16;
    g_ctx.light_dy = dy_q16;
    g_ctx.light_dz = dz_q16;
    g_ctx.lighting_enabled = (enable_lighting != 0);
}

int32_t midp_3d_aabb_visible(const void *model_q16, const void *bounds_q16) {
    if (!bounds_q16) return 1;
    const int32_t *b = static_cast<const int32_t *>(bounds_q16);
    int32_t mv[16];
    int32_t mvp[16];
    if (model_q16) {
        mat4_mul(g_ctx.view, static_cast<const int32_t *>(model_q16), mv);
    } else {
        memcpy(mv, g_ctx.view, sizeof(mv));
    }
    mat4_mul(g_ctx.proj, mv, mvp);

    int64_t w_near = 256;
    if (g_ctx.proj[11] < -32768 && g_ctx.proj[14] < 0) {
        int64_t cam_near = (-static_cast<int64_t>(g_ctx.proj[14])) >> 1;
        w_near = cam_near >> 1;
        if (w_near < 1024) w_near = 1024;
        if (w_near > 16384) w_near = 16384;
    }

    uint8_t all_out = 0x1Fu;
    for (int i = 0; i < 8; i++) {
        int32_t x = (i & 1) ? b[3] : b[0];
        int32_t y = (i & 2) ? b[4] : b[1];
        int32_t z = (i & 4) ? b[5] : b[2];
        Vec4 c = mat4_xform(mvp, x, y, z);
        uint8_t out = 0u;
        if (c.x < -c.w) out |= 1u;
        if (c.x >  c.w) out |= 2u;
        if (c.y < -c.w) out |= 4u;
        if (c.y >  c.w) out |= 8u;
        if (c.w < w_near) out |= 16u;
        all_out &= out;
        if (all_out == 0u) return 1;
    }
    return 0;
}

void midp_3d_draw_triangles(
    void *model_q16,
    void *pos_xyz_q16, int32_t vertex_count,
    void *uv_q16,
    void *colors_argb,
    void *norms_q14,
    void *indices_u16, int32_t index_count,
    int32_t tex_img_handle,
    int32_t blend_mode,
    int32_t cull_mode,
    int32_t z_test,
    int32_t z_write) {

    ensure_rcp_lut();
    MidpImage *dst = midp_image_slot_mut(g_ctx.target_handle);
    if (!dst || !dst->is_mutable || !pos_xyz_q16 || !indices_u16 || vertex_count <= 0 || index_count < 3)
        return;

    MidpImage *tex = (tex_img_handle > 0) ? midp_image_slot_mut(tex_img_handle) : nullptr;
    const uint16_t *idx = static_cast<const uint16_t *>(indices_u16);

    int32_t mv[16];
    int32_t mvp[16];
    if (model_q16) {
        mat4_mul(g_ctx.view, static_cast<const int32_t *>(model_q16), mv);
    } else {
        memcpy(mv, g_ctx.view, sizeof(mv));
    }
    mat4_mul(g_ctx.proj, mv, mvp);

    /* Precompute viewport clip bounds and rasterizer parameters once per draw call */
    int32_t cy0 = g_ctx.vp_y < 0 ? 0 : g_ctx.vp_y;
    int32_t cy1 = (g_ctx.vp_y + g_ctx.vp_h > dst->height) ? dst->height : (g_ctx.vp_y + g_ctx.vp_h);
    int32_t cx0 = g_ctx.vp_x < 0 ? 0 : g_ctx.vp_x;
    int32_t cx1 = (g_ctx.vp_x + g_ctx.vp_w > dst->width) ? dst->width : (g_ctx.vp_x + g_ctx.vp_w);
    if (cx0 >= cx1 || cy0 >= cy1) return;

    bool prof = midp_profile_enabled();
    uint32_t t0 = prof ? midp_plat_ticks_ms() : 0u;

    RasterParams rp;
    rp.dst = dst;
    rp.zbuf = g_ctx.zbuf;
    rp.zbuf_w = g_ctx.zbuf_w;
    rp.zbuf_h = g_ctx.zbuf_h;
    rp.cx0 = cx0;
    rp.cx1 = cx1;
    rp.has_tex = (tex && tex->rgb565 && tex->width > 0 && tex->height > 0);
    rp.tex_w = rp.has_tex ? tex->width : 0;
    rp.tex_h = rp.has_tex ? tex->height : 0;
    rp.tex_pot = rp.has_tex && ((rp.tex_w & (rp.tex_w - 1)) == 0) && ((rp.tex_h & (rp.tex_h - 1)) == 0);
    rp.w_mask = static_cast<uint32_t>(rp.tex_w - 1);
    rp.h_mask = static_cast<uint32_t>(rp.tex_h - 1);
    rp.w_shift = 0;
    if (rp.tex_pot) {
        while ((1 << rp.w_shift) < rp.tex_w) rp.w_shift++;
    }
    if (rp.has_tex && rp.tex_pot && !tex->is_mutable && tex->tex_mip == nullptr) {
        ensure_tex_mip(tex);
    }
    rp.mip = (rp.has_tex && rp.tex_pot) ? tex->tex_mip : nullptr;
    rp.mip_max = rp.mip ? rp.mip->max_level : 0u;
    rp.use_colorkey = (rp.mip != nullptr && rp.mip->has_colorkey != 0u);
    rp.tex_px = rp.has_tex ? tex->rgb565 : nullptr;
    rp.tex_alpha = rp.has_tex ? tex->alpha : nullptr;
    rp.clamp_s = (blend_mode & 0x100) != 0;
    rp.clamp_t = (blend_mode & 0x200) != 0;
    blend_mode &= 0xFF;

    bool has_nonwhite_light = (g_ctx.lighting_enabled && norms_q14 != nullptr &&
                               (g_ctx.ambient_rgb != 0x00FFFFFFu || g_ctx.dir_rgb != 0u));
    /* If MODULATE is requested on a textured mesh whose vertex/light color is guaranteed pure white,
       downgrade to REPLACE so it hits the zero-branch PoT texture fast paths. */
    if (blend_mode == MIDP_3D_BLEND_MODULATE && rp.has_tex && colors_argb == nullptr && !has_nonwhite_light) {
        blend_mode = MIDP_3D_BLEND_REPLACE;
    }
    rp.blend_mode = blend_mode;
    rp.need_rgb = !rp.has_tex ||
                  (blend_mode == MIDP_3D_BLEND_MODULATE) ||
                  (blend_mode == MIDP_3D_BLEND_ALPHA && (colors_argb != nullptr || has_nonwhite_light));
    rp.z_test = (z_test != 0);
    rp.z_write = (z_write != 0);
    const bool has_soft_alpha = rp.has_tex && rp.tex_alpha && (tex->alpha_mode == MIDP_ALPHA_8BIT);
    rp.fast_path = 0;
    if (rp.tex_pot && rp.w_shift <= 16) {
        if (blend_mode == MIDP_3D_BLEND_ADD) {
            if (!rp.need_rgb && rp.z_test && rp.zbuf) {
                rp.fast_path = 10;
            }
        } else if (blend_mode != MIDP_3D_BLEND_HALF && blend_mode != MIDP_3D_BLEND_SUB) {
            if (!rp.clamp_s && !rp.clamp_t) {
                if (!rp.need_rgb) {
                    if (!rp.tex_alpha) {
                        if (!rp.z_test && !rp.z_write) rp.fast_path = 3;
                        else if (rp.z_test && rp.z_write && rp.zbuf) rp.fast_path = 1;
                        else if (rp.z_test && !rp.z_write && rp.zbuf) rp.fast_path = 4;
                    } else if (blend_mode == MIDP_3D_BLEND_ALPHA && has_soft_alpha) {
                        if (rp.z_test && !rp.z_write && rp.zbuf) rp.fast_path = 5;
                        else if (rp.z_test && rp.z_write && rp.zbuf) rp.fast_path = 6;
                    } else if (rp.z_test && rp.z_write && rp.zbuf) {
                        rp.fast_path = 2;
                    }
                } else if (blend_mode == MIDP_3D_BLEND_MODULATE && !rp.tex_alpha &&
                           rp.z_test && rp.z_write && rp.zbuf) {
                    rp.fast_path = 7;
                }
            } else if (rp.z_test && rp.zbuf) {
                if (!rp.need_rgb && !rp.tex_alpha && rp.z_write) {
                    rp.fast_path = 8;
                } else if (rp.tex_alpha && blend_mode == MIDP_3D_BLEND_ALPHA) {
                    if (!rp.z_write && !rp.need_rgb) rp.fast_path = 11;
                    else if (rp.z_write) rp.fast_path = 9;
                }
            }
        }
    }
    switch (rp.fast_path) {
        case 1:  rp.chunk_fn = chunk_fp1_opaque_zrw; break;
        case 2:  rp.chunk_fn = chunk_fp2_cutout_zrw; break;
        case 3:  rp.chunk_fn = chunk_fp3_opaque_noz; break;
        case 4:  rp.chunk_fn = chunk_fp4_opaque_zro; break;
        case 5:  rp.chunk_fn = chunk_fp5_alpha_zro; break;
        case 6:  rp.chunk_fn = chunk_fp6_alpha_zrw; break;
        case 8:  rp.chunk_fn = chunk_fp8_clamp_opaque; break;
        case 10: rp.chunk_fn = chunk_fp10_add; break;
        case 11: rp.chunk_fn = chunk_fp11_clamp_alpha_zro; break;
        default: rp.chunk_fn = nullptr; break;
    }

    int64_t w_near = 256;
    if (g_ctx.proj[11] < -32768 && g_ctx.proj[14] < 0) {
        int64_t cam_near = (-static_cast<int64_t>(g_ctx.proj[14])) >> 1;
        w_near = cam_near >> 1;
        if (w_near < 1024) w_near = 1024;
        if (w_near > 16384) w_near = 16384;
    }

    TransformCtx tc;
    tc.mvp = mvp;
    tc.pos = static_cast<const int32_t *>(pos_xyz_q16);
    tc.uv = static_cast<const int32_t *>(uv_q16);
    tc.col = static_cast<const uint32_t *>(colors_argb);
    tc.nrm = static_cast<const int16_t *>(norms_q14);
    tc.half_w = g_ctx.vp_w >> 1;
    tc.half_h = g_ctx.vp_h >> 1;
    tc.cx = g_ctx.vp_x + tc.half_w;
    tc.cy = g_ctx.vp_y + tc.half_h;
    tc.cx0_q4 = cx0 << 4;
    tc.cx1_q4 = cx1 << 4;
    tc.cy0_q4 = cy0 << 4;
    tc.cy1_q4 = cy1 << 4;
    tc.tex_w = rp.tex_w;
    tc.tex_h = rp.tex_h;
    tc.w_near = w_near;
    tc.has_uv = (tc.uv != nullptr && rp.has_tex);
    tc.need_vcolor = rp.need_rgb;
    tc.do_light = (rp.need_rgb && g_ctx.lighting_enabled && tc.nrm != nullptr);
    if (tc.do_light && model_q16 != nullptr) {
        const int32_t *mm = static_cast<const int32_t *>(model_q16);
        int64_t lx = g_ctx.light_dx;
        int64_t ly = g_ctx.light_dy;
        int64_t lz = g_ctx.light_dz;
        tc.ldx = static_cast<int32_t>(((static_cast<int64_t>(mm[0]) * lx + static_cast<int64_t>(mm[1]) * ly + static_cast<int64_t>(mm[2])  * lz) >> 16) >> 2);
        tc.ldy = static_cast<int32_t>(((static_cast<int64_t>(mm[4]) * lx + static_cast<int64_t>(mm[5]) * ly + static_cast<int64_t>(mm[6])  * lz) >> 16) >> 2);
        tc.ldz = static_cast<int32_t>(((static_cast<int64_t>(mm[8]) * lx + static_cast<int64_t>(mm[9]) * ly + static_cast<int64_t>(mm[10]) * lz) >> 16) >> 2);
    } else {
        tc.ldx = g_ctx.light_dx >> 2;
        tc.ldy = g_ctx.light_dy >> 2;
        tc.ldz = g_ctx.light_dz >> 2;
    }
    tc.ar = static_cast<int32_t>((g_ctx.ambient_rgb >> 16) & 0xFFu);
    tc.ag = static_cast<int32_t>((g_ctx.ambient_rgb >> 8) & 0xFFu);
    tc.ab = static_cast<int32_t>(g_ctx.ambient_rgb & 0xFFu);
    tc.dr = static_cast<int32_t>((g_ctx.dir_rgb >> 16) & 0xFFu);
    tc.dg = static_cast<int32_t>((g_ctx.dir_rgb >> 8) & 0xFFu);
    tc.db = static_cast<int32_t>(g_ctx.dir_rgb & 0xFFu);

    /* Advance generation counter for per-draw vertex cache */
    uint32_t gen = ++g_vcache_gen;
    if (gen == 0u) {
        memset(g_vcache_stamp, 0, sizeof(g_vcache_stamp));
        gen = ++g_vcache_gen;
    }

    for (int32_t i = 0; i + 2 < index_count; i += 3) {
        uint16_t i0 = idx[i];
        uint16_t i1 = idx[i + 1];
        uint16_t i2 = idx[i + 2];
        if (i0 >= vertex_count || i1 >= vertex_count || i2 >= vertex_count) continue;

        uint16_t tri[3] = { i0, i1, i2 };
        ScreenVert sv[3];
        int clip_cnt = 0;

        for (int k = 0; k < 3; k++) {
            uint16_t vi = tri[k];
            if (vi < VCACHE_SIZE) {
                if (g_vcache_stamp[vi] != gen) {
                    g_vcache[vi] = transform_vertex(tc, vi);
                    g_vcache_stamp[vi] = gen;
                }
                sv[k] = g_vcache[vi];
            } else {
                sv[k] = transform_vertex(tc, vi);
            }
            if (sv[k].clipped) clip_cnt++;
        }
        if (clip_cnt == 3) continue;
        if (clip_cnt > 0) {
            clip_and_raster_near(tc, rp, cy0, cy1, cx0, cx1, cull_mode, i0, i1, i2);
            continue;
        }
        if ((sv[0].outcode & sv[1].outcode & sv[2].outcode) != 0u) continue;

        emit_screen_triangle(rp, cy0, cy1, cx0, cx1, cull_mode, sv[0], sv[1], sv[2]);
    }
    if (prof) {
        midp_profile_add_3d(midp_plat_ticks_ms() - t0, 1u, static_cast<uint32_t>(index_count / 3));
    }
}

void midp_3d_m3g_skin(
    void *bone_mats_q16, int32_t bone_count,
    void *rest_pos_q16,
    void *rest_norm_q14,
    void *vtx_start,
    void *vtx_len,
    void *entry_bone,
    void *entry_weight_q16,
    int32_t v_count,
    void *out_pos_q16,
    void *out_norm_q14) {
    if (!bone_mats_q16 || bone_count <= 0 || !rest_pos_q16 || !vtx_start || !vtx_len ||
        !entry_bone || !entry_weight_q16 || v_count <= 0 || !out_pos_q16) {
        return;
    }
    const int32_t *mats = static_cast<const int32_t *>(bone_mats_q16);
    const int32_t *rpos = static_cast<const int32_t *>(rest_pos_q16);
    const int16_t *rnorm = static_cast<const int16_t *>(rest_norm_q14);
    const int32_t *vstart = static_cast<const int32_t *>(vtx_start);
    const uint8_t *vlen = static_cast<const uint8_t *>(vtx_len);
    const int16_t *ebone = static_cast<const int16_t *>(entry_bone);
    const int32_t *ewq16 = static_cast<const int32_t *>(entry_weight_q16);
    int32_t *opos = static_cast<int32_t *>(out_pos_q16);
    int16_t *onorm = static_cast<int16_t *>(out_norm_q14);

    if (rnorm != nullptr && onorm != nullptr) {
        for (int32_t v = 0; v < v_count; v++) {
            uint8_t cnt = vlen[v];
            if (cnt == 0u) continue;
            const int32_t p3 = v * 3;
            const int32_t px = rpos[p3], py = rpos[p3 + 1], pz = rpos[p3 + 2];
            const int32_t nx = rnorm[p3], ny = rnorm[p3 + 1], nz = rnorm[p3 + 2];
            const int32_t off = vstart[v];
            int32_t out_nx, out_ny, out_nz;
            if (cnt == 1u) {
                int32_t bi = static_cast<uint16_t>(ebone[off]);
                if (bi >= bone_count) continue;
                const int32_t *q = mats + bi * 12;
                opos[p3]     = static_cast<int32_t>((static_cast<int64_t>(q[0]) * px + static_cast<int64_t>(q[1]) * py + static_cast<int64_t>(q[2])  * pz) >> 16) + q[3];
                opos[p3 + 1] = static_cast<int32_t>((static_cast<int64_t>(q[4]) * px + static_cast<int64_t>(q[5]) * py + static_cast<int64_t>(q[6])  * pz) >> 16) + q[7];
                opos[p3 + 2] = static_cast<int32_t>((static_cast<int64_t>(q[8]) * px + static_cast<int64_t>(q[9]) * py + static_cast<int64_t>(q[10]) * pz) >> 16) + q[11];
                out_nx = static_cast<int32_t>((static_cast<int64_t>(q[0]) * nx + static_cast<int64_t>(q[1]) * ny + static_cast<int64_t>(q[2])  * nz) >> 16);
                out_ny = static_cast<int32_t>((static_cast<int64_t>(q[4]) * nx + static_cast<int64_t>(q[5]) * ny + static_cast<int64_t>(q[6])  * nz) >> 16);
                out_nz = static_cast<int32_t>((static_cast<int64_t>(q[8]) * nx + static_cast<int64_t>(q[9]) * ny + static_cast<int64_t>(q[10]) * nz) >> 16);
            } else {
                int64_t apx = 0, apy = 0, apz = 0;
                int64_t anx = 0, any = 0, anz = 0;
                for (uint8_t k = 0; k < cnt; k++) {
                    const int32_t idx = off + k;
                    int32_t bi = static_cast<uint16_t>(ebone[idx]);
                    if (bi >= bone_count) continue;
                    const int32_t *q = mats + bi * 12;
                    const int64_t wq = ewq16[idx];
                    const int64_t tpx = ((static_cast<int64_t>(q[0]) * px + static_cast<int64_t>(q[1]) * py + static_cast<int64_t>(q[2])  * pz) >> 16) + q[3];
                    const int64_t tpy = ((static_cast<int64_t>(q[4]) * px + static_cast<int64_t>(q[5]) * py + static_cast<int64_t>(q[6])  * pz) >> 16) + q[7];
                    const int64_t tpz = ((static_cast<int64_t>(q[8]) * px + static_cast<int64_t>(q[9]) * py + static_cast<int64_t>(q[10]) * pz) >> 16) + q[11];
                    apx += tpx * wq;
                    apy += tpy * wq;
                    apz += tpz * wq;
                    const int64_t tnx = (static_cast<int64_t>(q[0]) * nx + static_cast<int64_t>(q[1]) * ny + static_cast<int64_t>(q[2])  * nz) >> 16;
                    const int64_t tny = (static_cast<int64_t>(q[4]) * nx + static_cast<int64_t>(q[5]) * ny + static_cast<int64_t>(q[6])  * nz) >> 16;
                    const int64_t tnz = (static_cast<int64_t>(q[8]) * nx + static_cast<int64_t>(q[9]) * ny + static_cast<int64_t>(q[10]) * nz) >> 16;
                    anx += tnx * wq;
                    any += tny * wq;
                    anz += tnz * wq;
                }
                opos[p3]     = static_cast<int32_t>(apx >> 16);
                opos[p3 + 1] = static_cast<int32_t>(apy >> 16);
                opos[p3 + 2] = static_cast<int32_t>(apz >> 16);
                out_nx = static_cast<int32_t>(anx >> 16);
                out_ny = static_cast<int32_t>(any >> 16);
                out_nz = static_cast<int32_t>(anz >> 16);
            }
            onorm[p3]     = static_cast<int16_t>(clamp_q14(out_nx));
            onorm[p3 + 1] = static_cast<int16_t>(clamp_q14(out_ny));
            onorm[p3 + 2] = static_cast<int16_t>(clamp_q14(out_nz));
        }
    } else {
        for (int32_t v = 0; v < v_count; v++) {
            uint8_t cnt = vlen[v];
            if (cnt == 0u) continue;
            const int32_t p3 = v * 3;
            const int32_t px = rpos[p3], py = rpos[p3 + 1], pz = rpos[p3 + 2];
            const int32_t off = vstart[v];
            if (cnt == 1u) {
                int32_t bi = static_cast<uint16_t>(ebone[off]);
                if (bi >= bone_count) continue;
                const int32_t *q = mats + bi * 12;
                opos[p3]     = static_cast<int32_t>((static_cast<int64_t>(q[0]) * px + static_cast<int64_t>(q[1]) * py + static_cast<int64_t>(q[2])  * pz) >> 16) + q[3];
                opos[p3 + 1] = static_cast<int32_t>((static_cast<int64_t>(q[4]) * px + static_cast<int64_t>(q[5]) * py + static_cast<int64_t>(q[6])  * pz) >> 16) + q[7];
                opos[p3 + 2] = static_cast<int32_t>((static_cast<int64_t>(q[8]) * px + static_cast<int64_t>(q[9]) * py + static_cast<int64_t>(q[10]) * pz) >> 16) + q[11];
            } else {
                int64_t apx = 0, apy = 0, apz = 0;
                for (uint8_t k = 0; k < cnt; k++) {
                    const int32_t idx = off + k;
                    int32_t bi = static_cast<uint16_t>(ebone[idx]);
                    if (bi >= bone_count) continue;
                    const int32_t *q = mats + bi * 12;
                    const int64_t wq = ewq16[idx];
                    const int64_t tpx = ((static_cast<int64_t>(q[0]) * px + static_cast<int64_t>(q[1]) * py + static_cast<int64_t>(q[2])  * pz) >> 16) + q[3];
                    const int64_t tpy = ((static_cast<int64_t>(q[4]) * px + static_cast<int64_t>(q[5]) * py + static_cast<int64_t>(q[6])  * pz) >> 16) + q[7];
                    const int64_t tpz = ((static_cast<int64_t>(q[8]) * px + static_cast<int64_t>(q[9]) * py + static_cast<int64_t>(q[10]) * pz) >> 16) + q[11];
                    apx += tpx * wq;
                    apy += tpy * wq;
                    apz += tpz * wq;
                }
                opos[p3]     = static_cast<int32_t>(apx >> 16);
                opos[p3 + 1] = static_cast<int32_t>(apy >> 16);
                opos[p3 + 2] = static_cast<int32_t>(apz >> 16);
            }
        }
    }
}

void midp_3d_mascot_eval_action(
    int32_t num_bones,
    int32_t frame_q16,
    void *bone_desc,
    void *track_data,
    void *out_mats_412) {
    if (num_bones <= 0 || !bone_desc || !out_mats_412) return;
    const int32_t *bdesc = static_cast<const int32_t *>(bone_desc);
    const int16_t *td = static_cast<const int16_t *>(track_data);
    int32_t *out_all = static_cast<int32_t *>(out_mats_412);

    for (int32_t b = 0; b < num_bones; b++) {
        const int32_t *desc = bdesc + b * 10;
        int32_t *out = out_all + b * 12;
        int32_t type = desc[0];
        if (type == 1) {
            set_identity_412(out);
            continue;
        }
        if (type == 0) {
            int32_t soff = desc[1];
            if (soff >= 0 && td != nullptr) {
                for (int32_t i = 0; i < 12; i++) {
                    out[i] = static_cast<int32_t>(td[soff + i]);
                }
            } else {
                set_identity_412(out);
            }
            continue;
        }
        if (type < 2 || type > 6 || td == nullptr) {
            set_identity_412(out);
            continue;
        }

        int32_t tx = 0, ty = 0, tz = 0;
        if (desc[3] > 0) {
            sample_vec3_track(td, desc[2], desc[3], frame_q16, 0, tx, ty, tz);
        }

        int32_t m00 = Q16_ONE, m01 = 0,       m02 = 0;
        int32_t m10 = 0,       m11 = Q16_ONE, m12 = 0;
        int32_t m20 = 0,       m21 = 0,       m22 = Q16_ONE;

        if (desc[7] > 0) {
            int32_t rx, ry, rz;
            sample_vec3_track(td, desc[6], desc[7], frame_q16, 8, rx, ry, rz);
            uint64_t len2 = static_cast<uint64_t>(
                static_cast<int64_t>(rx) * rx +
                static_cast<int64_t>(ry) * ry +
                static_cast<int64_t>(rz) * rz);
            uint32_t len = isqrt64(len2);
            if (len > 0u) {
                int64_t len64 = static_cast<int64_t>(len);
                int32_t x_q16 = static_cast<int32_t>((static_cast<int64_t>(rx) << 16) / len64);
                int32_t y_q16 = static_cast<int32_t>((static_cast<int64_t>(ry) << 16) / len64);
                int32_t z_q16 = static_cast<int32_t>((static_cast<int64_t>(rz) << 16) / len64);
                int64_t xx = static_cast<int64_t>(x_q16) * x_q16;
                int64_t yy = static_cast<int64_t>(y_q16) * y_q16;
                int64_t denom = xx + yy;
                if (denom > 0) {
                    int64_t omz = static_cast<int64_t>(Q16_ONE) - z_q16;
                    int32_t b_q16 = static_cast<int32_t>((-(static_cast<int64_t>(x_q16) * y_q16) * omz) / denom);
                    m00 = z_q16 + static_cast<int32_t>((yy * omz) / denom);
                    m01 = b_q16;
                    m02 = x_q16;
                    m10 = b_q16;
                    m11 = z_q16 + static_cast<int32_t>((xx * omz) / denom);
                    m12 = y_q16;
                    m20 = -x_q16;
                    m21 = -y_q16;
                    m22 = z_q16;
                } else {
                    m00 = Q16_ONE; m01 = 0;     m02 = 0;
                    m10 = 0;       m11 = z_q16; m12 = 0;
                    m20 = 0;       m21 = 0;     m22 = z_q16;
                }
            }
        }

        if (desc[9] > 0) {
            int32_t ang = sample_roll_track(td, desc[8], desc[9], frame_q16);
            if ((ang & 0xFFFF) != 0) {
                int32_t s = fast_sin_q16(ang);
                int32_t c = fast_cos_q16(ang);
                int32_t n00 = static_cast<int32_t>((static_cast<int64_t>(m00) * c + static_cast<int64_t>(m01) * s) >> 16);
                int32_t n01 = static_cast<int32_t>((static_cast<int64_t>(m01) * c - static_cast<int64_t>(m00) * s) >> 16);
                int32_t n10 = static_cast<int32_t>((static_cast<int64_t>(m10) * c + static_cast<int64_t>(m11) * s) >> 16);
                int32_t n11 = static_cast<int32_t>((static_cast<int64_t>(m11) * c - static_cast<int64_t>(m10) * s) >> 16);
                int32_t n20 = static_cast<int32_t>((static_cast<int64_t>(m20) * c + static_cast<int64_t>(m21) * s) >> 16);
                int32_t n21 = static_cast<int32_t>((static_cast<int64_t>(m21) * c - static_cast<int64_t>(m20) * s) >> 16);
                m00 = n00; m01 = n01;
                m10 = n10; m11 = n11;
                m20 = n20; m21 = n21;
            }
        }

        if (desc[5] > 0) {
            int32_t sx, sy, sz;
            sample_vec3_track(td, desc[4], desc[5], frame_q16, 4, sx, sy, sz);
            m00 = static_cast<int32_t>((static_cast<int64_t>(m00) * sx) >> 16);
            m01 = static_cast<int32_t>((static_cast<int64_t>(m01) * sy) >> 16);
            m02 = static_cast<int32_t>((static_cast<int64_t>(m02) * sz) >> 16);
            m10 = static_cast<int32_t>((static_cast<int64_t>(m10) * sx) >> 16);
            m11 = static_cast<int32_t>((static_cast<int64_t>(m11) * sy) >> 16);
            m12 = static_cast<int32_t>((static_cast<int64_t>(m12) * sz) >> 16);
            m20 = static_cast<int32_t>((static_cast<int64_t>(m20) * sx) >> 16);
            m21 = static_cast<int32_t>((static_cast<int64_t>(m21) * sy) >> 16);
            m22 = static_cast<int32_t>((static_cast<int64_t>(m22) * sz) >> 16);
        }

        out[0]  = m00 >> 4; out[1]  = m01 >> 4; out[2]  = m02 >> 4; out[3]  = tx;
        out[4]  = m10 >> 4; out[5]  = m11 >> 4; out[6]  = m12 >> 4; out[7]  = ty;
        out[8]  = m20 >> 4; out[9]  = m21 >> 4; out[10] = m22 >> 4; out[11] = tz;
    }
}

void midp_3d_mascot_skin(
    int32_t num_bones,
    void *bone_seg_verts,
    void *bone_parent,
    void *bind_mats_412,
    void *action_mats_412,
    void *world_mats_412,
    int32_t num_verts,
    void *v_xyz_s16,
    void *n_xyz_s16,
    void *w_xyz_s32,
    void *wn_xyz_s16,
    void *c_tri_v, int32_t c_vert_count, void *c_pos_q16, void *c_norms_q14,
    void *t_tri_v, int32_t t_vert_count, void *t_pos_q16, void *t_norms_q14) {
    if (num_verts <= 0 || !v_xyz_s16 || !w_xyz_s32) return;

    const int16_t *v_s16 = static_cast<const int16_t *>(v_xyz_s16);
    const int16_t *n_s16 = static_cast<const int16_t *>(n_xyz_s16);
    int32_t *w_s32 = static_cast<int32_t *>(w_xyz_s32);
    int16_t *wn_s16 = static_cast<int16_t *>(wn_xyz_s16);
    const bool has_norms = (n_s16 != nullptr && wn_s16 != nullptr);

    if (num_bones > 0 && bone_seg_verts && bone_parent && bind_mats_412 && world_mats_412) {
        const int32_t *seg_verts = static_cast<const int32_t *>(bone_seg_verts);
        const int32_t *parents = static_cast<const int32_t *>(bone_parent);
        const int32_t *bind = static_cast<const int32_t *>(bind_mats_412);
        const int32_t *act = static_cast<const int32_t *>(action_mats_412);
        int32_t *world = static_cast<int32_t *>(world_mats_412);

        int32_t tmp_local[12];
        int32_t v_cursor = 0;

        for (int32_t b = 0; b < num_bones; b++) {
            const int32_t lo = b * 12;
            const int32_t parent = parents[b];
            const int32_t *local_mat = bind + lo;
            if (act != nullptr && !is_identity_412(act + lo)) {
                mul_mat_412(bind + lo, act + lo, tmp_local);
                local_mat = tmp_local;
            }
            if (parent >= 0 && parent < b) {
                mul_mat_412(world + parent * 12, local_mat, world + lo);
            } else {
                memcpy(world + lo, local_mat, 12 * sizeof(int32_t));
            }

            const int32_t *wm = world + lo;
            const int64_t m00 = wm[0], m01 = wm[1], m02 = wm[2];  const int32_t m03 = wm[3];
            const int64_t m10 = wm[4], m11 = wm[5], m12 = wm[6];  const int32_t m13 = wm[7];
            const int64_t m20 = wm[8], m21 = wm[9], m22 = wm[10]; const int32_t m23 = wm[11];

            int32_t end_v = v_cursor + seg_verts[b];
            if (end_v > num_verts) end_v = num_verts;

            if (has_norms) {
                for (; v_cursor < end_v; v_cursor++) {
                    const int32_t v3 = v_cursor * 3;
                    const int32_t x = v_s16[v3], y = v_s16[v3 + 1], z = v_s16[v3 + 2];
                    w_s32[v3]     = static_cast<int32_t>((m00 * x + m01 * y + m02 * z) >> 12) + m03;
                    w_s32[v3 + 1] = static_cast<int32_t>((m10 * x + m11 * y + m12 * z) >> 12) + m13;
                    w_s32[v3 + 2] = static_cast<int32_t>((m20 * x + m21 * y + m22 * z) >> 12) + m23;
                    const int32_t bx = n_s16[v3], by = n_s16[v3 + 1], bz = n_s16[v3 + 2];
                    wn_s16[v3]     = static_cast<int16_t>(shl_s32(static_cast<int32_t>((m00 * bx + m01 * by + m02 * bz) >> 12), 2));
                    wn_s16[v3 + 1] = static_cast<int16_t>(shl_s32(static_cast<int32_t>((m10 * bx + m11 * by + m12 * bz) >> 12), 2));
                    wn_s16[v3 + 2] = static_cast<int16_t>(shl_s32(static_cast<int32_t>((m20 * bx + m21 * by + m22 * bz) >> 12), 2));
                }
            } else {
                for (; v_cursor < end_v; v_cursor++) {
                    const int32_t v3 = v_cursor * 3;
                    const int32_t x = v_s16[v3], y = v_s16[v3 + 1], z = v_s16[v3 + 2];
                    w_s32[v3]     = static_cast<int32_t>((m00 * x + m01 * y + m02 * z) >> 12) + m03;
                    w_s32[v3 + 1] = static_cast<int32_t>((m10 * x + m11 * y + m12 * z) >> 12) + m13;
                    w_s32[v3 + 2] = static_cast<int32_t>((m20 * x + m21 * y + m22 * z) >> 12) + m23;
                }
            }
        }
    } else {
        const int32_t total = num_verts * 3;
        if (has_norms) {
            for (int32_t i = 0; i < total; i++) {
                w_s32[i] = static_cast<int32_t>(v_s16[i]);
                wn_s16[i] = static_cast<int16_t>(shl_s32(static_cast<int32_t>(n_s16[i]), 2));
            }
        } else {
            for (int32_t i = 0; i < total; i++) {
                w_s32[i] = static_cast<int32_t>(v_s16[i]);
            }
        }
    }

    flatten_mascot_buf(
        w_s32, wn_s16, num_verts,
        static_cast<const int32_t *>(c_tri_v), c_vert_count,
        static_cast<int32_t *>(c_pos_q16), static_cast<int16_t *>(c_norms_q14));
    flatten_mascot_buf(
        w_s32, wn_s16, num_verts,
        static_cast<const int32_t *>(t_tri_v), t_vert_count,
        static_cast<int32_t *>(t_pos_q16), static_cast<int16_t *>(t_norms_q14));
}

} // extern "C"
