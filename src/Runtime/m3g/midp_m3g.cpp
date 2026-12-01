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
constexpr int32_t VCACHE_SIZE = 2048;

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

inline int32_t div_step_q20(int64_t diff, int32_t denom, uint32_t inv20) {
    if (denom < RCP_LUT_SIZE) {
        return mul_rcp20(diff, inv20);
    }
    return static_cast<int32_t>(diff / denom);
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
    uint32_t alpha = static_cast<uint32_t>(a);
    uint32_t inv_a = 255u - alpha;
    uint32_t frb = ((static_cast<uint32_t>(fg) & 0xF800u) << 5) | (static_cast<uint32_t>(fg) & 0x001Fu);
    uint32_t brb = ((static_cast<uint32_t>(bg) & 0xF800u) << 5) | (static_cast<uint32_t>(bg) & 0x001Fu);
    uint32_t rb = (frb * alpha + brb * inv_a + 0x00800080u) >> 8;
    uint32_t fg_g = static_cast<uint32_t>(fg) & 0x07E0u;
    uint32_t bg_g = static_cast<uint32_t>(bg) & 0x07E0u;
    uint32_t g = ((fg_g * alpha + bg_g * inv_a + (128u << 5)) >> 8) & 0x07E0u;
    return static_cast<uint16_t>(((rb >> 5) & 0xF800u) | g | (rb & 0x001Fu));
}

inline uint16_t scale_rgb565_a8(uint16_t c, uint8_t a) {
    uint32_t alpha = static_cast<uint32_t>(a);
    uint32_t rb = (((static_cast<uint32_t>(c) & 0xF800u) << 5) | (static_cast<uint32_t>(c) & 0x001Fu));
    rb = (rb * alpha + 0x00800080u) >> 8;
    uint32_t g = (((static_cast<uint32_t>(c) & 0x07E0u) * alpha + (128u << 5)) >> 8) & 0x07E0u;
    return static_cast<uint16_t>(((rb >> 5) & 0xF800u) | g | (rb & 0x001Fu));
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
    uint32_t inv = (dy_q4 < RCP_LUT_SIZE) ? g_rcp_q20[dy_q4] : 0u;
    if (dy_q4 < RCP_LUT_SIZE) {
        e.dx = (static_cast<int64_t>(b.sx_q4 - a.sx_q4) * static_cast<int64_t>(inv)) >> 4;
        e.dz = static_cast<int32_t>((static_cast<int64_t>(b.z16 - a.z16) * static_cast<int64_t>(inv)) >> 8);
    } else {
        e.dx = (static_cast<int64_t>(b.sx_q4 - a.sx_q4) << 16) / dy_q4;
        e.dz = static_cast<int32_t>((static_cast<int64_t>(b.z16 - a.z16) << 12) / dy_q4);
    }
    int64_t pre_q4 = (static_cast<int64_t>(y_first) << 4) + 8LL - static_cast<int64_t>(a.sy_q4);
    e.x = (static_cast<int64_t>(a.sx_q4) << 12) + ((e.dx * pre_q4) >> 4);
    e.z = (a.z16 << 8) + static_cast<int32_t>((static_cast<int64_t>(e.dz) * pre_q4) >> 4);
    if (persp) {
        e.duq = div_step64_q20((b.uq - a.uq) << 4, dy_q4, inv);
        e.dvq = div_step64_q20((b.vq - a.vq) << 4, dy_q4, inv);
        e.dq24 = div_step_q20((static_cast<int64_t>(b.q24) - static_cast<int64_t>(a.q24)) << 4, dy_q4, inv);
        e.uq = a.uq + ((e.duq * pre_q4) >> 4);
        e.vq = a.vq + ((e.dvq * pre_q4) >> 4);
        e.q24 = a.q24 + static_cast<int32_t>((static_cast<int64_t>(e.dq24) * pre_q4) >> 4);
        e.u = e.v = e.du = e.dv = 0;
    } else if (has_tex) {
        e.du = div_step_q20((static_cast<int64_t>(b.u_q16) - static_cast<int64_t>(a.u_q16)) << 4, dy_q4, inv);
        e.dv = div_step_q20((static_cast<int64_t>(b.v_q16) - static_cast<int64_t>(a.v_q16)) << 4, dy_q4, inv);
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
        if (dy_q4 < RCP_LUT_SIZE) {
            e.dr = static_cast<int32_t>(static_cast<int64_t>(static_cast<int32_t>(b.r) - a.r) * static_cast<int64_t>(inv));
            e.dg = static_cast<int32_t>(static_cast<int64_t>(static_cast<int32_t>(b.g) - a.g) * static_cast<int64_t>(inv));
            e.db = static_cast<int32_t>(static_cast<int64_t>(static_cast<int32_t>(b.b) - a.b) * static_cast<int64_t>(inv));
        } else {
            e.dr = static_cast<int32_t>((static_cast<int64_t>(static_cast<int32_t>(b.r) - a.r) << 20) / dy_q4);
            e.dg = static_cast<int32_t>((static_cast<int64_t>(static_cast<int32_t>(b.g) - a.g) << 20) / dy_q4);
            e.db = static_cast<int32_t>((static_cast<int64_t>(static_cast<int32_t>(b.b) - a.b) << 20) / dy_q4);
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

struct RasterParams {
    MidpImage *dst;
    uint16_t *zbuf;
    int32_t zbuf_w;
    int32_t zbuf_h;
    int32_t cx0;
    int32_t cx1;
    const uint16_t *tex_px;
    const uint8_t *tex_alpha;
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
    int32_t fast_path; /* 0=general, 1..7=PoT repeat, 8=PoT clamp opaque ZRW, 9=PoT clamp alpha ZRW */
};

inline void draw_affine_chunk(const RasterParams &rp, uint16_t *fb_row, uint16_t *zb_row,
                              int32_t x_start, int32_t count,
                              int32_t cur_z, int32_t dz,
                              int32_t cur_u, int32_t du, int32_t cur_v, int32_t dv,
                              bool flat_rgb, int32_t cur_r, int32_t dr,
                              int32_t cur_g, int32_t dg, int32_t cur_b, int32_t db) {
    if (count <= 0) return;

    if (rp.fast_path == 3) {
        /* PoT opaque texture, no Z-test, no Z-write (e.g. skybox): 32-bit write coalescing */
        const uint16_t *tex_px = rp.tex_px;
        const uint32_t w_mask = rp.w_mask;
        const uint32_t h_mask = rp.h_mask;
        const int32_t w_shift = rp.w_shift;

        uint16_t *p = fb_row + x_start;
        if (count > 0 && (reinterpret_cast<uintptr_t>(p) & 2u)) {
            uint32_t tx = static_cast<uint32_t>(cur_u >> 16) & w_mask;
            uint32_t ty = static_cast<uint32_t>(cur_v >> 16) & h_mask;
            *p++ = tex_px[(ty << w_shift) | tx];
            cur_u += du; cur_v += dv;
            count--;
        }
        uint32_t *p32 = reinterpret_cast<uint32_t *>(p);
        while (count >= 2) {
            uint32_t tx0 = static_cast<uint32_t>(cur_u >> 16) & w_mask;
            uint32_t ty0 = static_cast<uint32_t>(cur_v >> 16) & h_mask;
            uint32_t c0 = tex_px[(ty0 << w_shift) | tx0];
            cur_u += du; cur_v += dv;
            uint32_t tx1 = static_cast<uint32_t>(cur_u >> 16) & w_mask;
            uint32_t ty1 = static_cast<uint32_t>(cur_v >> 16) & h_mask;
            uint32_t c1 = tex_px[(ty1 << w_shift) | tx1];
            cur_u += du; cur_v += dv;
            *p32++ = c0 | (c1 << 16);
            count -= 2;
        }
        if (count > 0) {
            uint32_t tx = static_cast<uint32_t>(cur_u >> 16) & w_mask;
            uint32_t ty = static_cast<uint32_t>(cur_v >> 16) & h_mask;
            *reinterpret_cast<uint16_t *>(p32) = tex_px[(ty << w_shift) | tx];
        }
        return;
    }

    if (rp.fast_path == 1 && zb_row) {
        /* PoT opaque texture, Z-test + Z-write */
        const uint16_t *tex_px = rp.tex_px;
        const uint32_t w_mask = rp.w_mask;
        const uint32_t h_mask = rp.h_mask;
        const int32_t w_shift = rp.w_shift;
        uint16_t *fp = fb_row + x_start;
        uint16_t *zp = zb_row + x_start;
        if (cur_z < 0) cur_z = 0;
        while (count--) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                uint32_t tx = static_cast<uint32_t>(cur_u >> 16) & w_mask;
                uint32_t ty = static_cast<uint32_t>(cur_v >> 16) & h_mask;
                *fp = tex_px[(ty << w_shift) | tx];
                *zp = zval;
            }
            fp++; zp++;
            cur_z += dz; cur_u += du; cur_v += dv;
        }
        return;
    }

    if (rp.fast_path == 2 && zb_row) {
        /* PoT alpha-cutout texture (trees/fences/banners), Z-test + Z-write */
        const uint16_t *tex_px = rp.tex_px;
        const uint8_t *tex_alpha = rp.tex_alpha;
        const uint32_t w_mask = rp.w_mask;
        const uint32_t h_mask = rp.h_mask;
        const int32_t w_shift = rp.w_shift;
        uint16_t *fp = fb_row + x_start;
        uint16_t *zp = zb_row + x_start;
        while (count--) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                uint32_t tx = static_cast<uint32_t>(cur_u >> 16) & w_mask;
                uint32_t ty = static_cast<uint32_t>(cur_v >> 16) & h_mask;
                uint32_t ti = (ty << w_shift) | tx;
                if (tex_alpha[ti] >= 128u) {
                    *fp = tex_px[ti];
                    *zp = zval;
                }
            }
            fp++; zp++;
            cur_z += dz; cur_u += du; cur_v += dv;
        }
        return;
    }

    if (rp.fast_path == 4 && zb_row) {
        /* PoT opaque texture, Z-test ON, Z-write OFF (e.g. far skybox) */
        const uint16_t *tex_px = rp.tex_px;
        const uint32_t w_mask = rp.w_mask;
        const uint32_t h_mask = rp.h_mask;
        const int32_t w_shift = rp.w_shift;
        uint16_t *fp = fb_row + x_start;
        uint16_t *zp = zb_row + x_start;
        while (count--) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                uint32_t tx = static_cast<uint32_t>(cur_u >> 16) & w_mask;
                uint32_t ty = static_cast<uint32_t>(cur_v >> 16) & h_mask;
                *fp = tex_px[(ty << w_shift) | tx];
            }
            fp++; zp++;
            cur_z += dz; cur_u += du; cur_v += dv;
        }
        return;
    }

    if (rp.fast_path == 5 && zb_row) {
        /* PoT 8-bit alpha-blended texture, Z-test ON, Z-write OFF (skyboxes, glows, glass) */
        const uint16_t *tex_px = rp.tex_px;
        const uint8_t *tex_alpha = rp.tex_alpha;
        const uint32_t w_mask = rp.w_mask;
        const uint32_t h_mask = rp.h_mask;
        const int32_t w_shift = rp.w_shift;
        uint16_t *fp = fb_row + x_start;
        uint16_t *zp = zb_row + x_start;
        while (count--) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                uint32_t tx = static_cast<uint32_t>(cur_u >> 16) & w_mask;
                uint32_t ty = static_cast<uint32_t>(cur_v >> 16) & h_mask;
                uint32_t ti = (ty << w_shift) | tx;
                uint8_t a = tex_alpha[ti];
                if (a >= 252u) {
                    *fp = tex_px[ti];
                } else if (a > 0u) {
                    *fp = blend_rgb565_a8(tex_px[ti], *fp, a);
                }
            }
            fp++; zp++;
            cur_z += dz; cur_u += du; cur_v += dv;
        }
        return;
    }

    if (rp.fast_path == 6 && zb_row) {
        /* PoT 8-bit alpha-blended texture, Z-test ON, Z-write ON (trees, foliage, RGBA atlases) */
        const uint16_t *tex_px = rp.tex_px;
        const uint8_t *tex_alpha = rp.tex_alpha;
        const uint32_t w_mask = rp.w_mask;
        const uint32_t h_mask = rp.h_mask;
        const int32_t w_shift = rp.w_shift;
        uint16_t *fp = fb_row + x_start;
        uint16_t *zp = zb_row + x_start;
        while (count--) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                uint32_t tx = static_cast<uint32_t>(cur_u >> 16) & w_mask;
                uint32_t ty = static_cast<uint32_t>(cur_v >> 16) & h_mask;
                uint32_t ti = (ty << w_shift) | tx;
                uint8_t a = tex_alpha[ti];
                if (a >= 252u) {
                    *fp = tex_px[ti];
                    *zp = zval;
                } else if (a > 0u) {
                    *fp = blend_rgb565_a8(tex_px[ti], *fp, a);
                    if (a >= 128u) *zp = zval;
                }
            }
            fp++; zp++;
            cur_z += dz; cur_u += du; cur_v += dv;
        }
        return;
    }

    if (rp.fast_path == 7 && zb_row) {
        /* PoT opaque texture + MODULATE (Gouraud or flat), Z-test ON, Z-write ON */
        const uint16_t *tex_px = rp.tex_px;
        const uint32_t w_mask = rp.w_mask;
        const uint32_t h_mask = rp.h_mask;
        const int32_t w_shift = rp.w_shift;
        uint16_t *fp = fb_row + x_start;
        uint16_t *zp = zb_row + x_start;
        if (flat_rgb) {
            uint32_t cr = static_cast<uint32_t>(cur_r < 0 ? 0 : (cur_r > 65280 ? 255 : (cur_r >> 8)));
            uint32_t cg = static_cast<uint32_t>(cur_g < 0 ? 0 : (cur_g > 65280 ? 255 : (cur_g >> 8)));
            uint32_t cb = static_cast<uint32_t>(cur_b < 0 ? 0 : (cur_b > 65280 ? 255 : (cur_b >> 8)));
            if ((cr & cg & cb) >= 255u) {
                while (count--) {
                    uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                    if (zval <= *zp) {
                        uint32_t tx = static_cast<uint32_t>(cur_u >> 16) & w_mask;
                        uint32_t ty = static_cast<uint32_t>(cur_v >> 16) & h_mask;
                        *fp = tex_px[(ty << w_shift) | tx];
                        *zp = zval;
                    }
                    fp++; zp++;
                    cur_z += dz; cur_u += du; cur_v += dv;
                }
            } else {
                while (count--) {
                    uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
                    if (zval <= *zp) {
                        uint32_t tx = static_cast<uint32_t>(cur_u >> 16) & w_mask;
                        uint32_t ty = static_cast<uint32_t>(cur_v >> 16) & h_mask;
                        uint16_t tc = tex_px[(ty << w_shift) | tx];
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
        while (count--) {
            uint16_t zval = static_cast<uint16_t>(cur_z >> 8);
            if (zval <= *zp) {
                uint32_t tx = static_cast<uint32_t>(cur_u >> 16) & w_mask;
                uint32_t ty = static_cast<uint32_t>(cur_v >> 16) & h_mask;
                uint16_t tc = tex_px[(ty << w_shift) | tx];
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

    if (rp.fast_path == 8 && zb_row) {
        /* PoT opaque texture with WRAP_CLAMP, Z-test + Z-write (e.g. MenuPanorama skybox) */
        const uint16_t *tex_px = rp.tex_px;
        const uint32_t w_mask = rp.w_mask;
        const uint32_t h_mask = rp.h_mask;
        const int32_t w_shift = rp.w_shift;
        const bool clamp_s = rp.clamp_s;
        const bool clamp_t = rp.clamp_t;
        uint16_t *fp = fb_row + x_start;
        uint16_t *zp = zb_row + x_start;
        if (cur_z < 0) cur_z = 0;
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
        return;
    }

    if (rp.fast_path == 9 && zb_row) {
        /* PoT clamped/mixed alpha texture (cutout + soft alpha), Z-test + Z-write, optional MODULATE/VColor */
        const uint16_t *tex_px = rp.tex_px;
        const uint8_t *tex_alpha = rp.tex_alpha;
        const uint32_t w_mask = rp.w_mask;
        const uint32_t h_mask = rp.h_mask;
        const int32_t w_shift = rp.w_shift;
        const bool clamp_s = rp.clamp_s;
        const bool clamp_t = rp.clamp_t;
        uint16_t *fp = fb_row + x_start;
        uint16_t *zp = zb_row + x_start;
        if (flat_rgb) {
            uint32_t cr = static_cast<uint32_t>(cur_r < 0 ? 0 : (cur_r > 65280 ? 255 : (cur_r >> 8)));
            uint32_t cg = static_cast<uint32_t>(cur_g < 0 ? 0 : (cur_g > 65280 ? 255 : (cur_g >> 8)));
            uint32_t cb = static_cast<uint32_t>(cur_b < 0 ? 0 : (cur_b > 65280 ? 255 : (cur_b >> 8)));
            if ((cr & cg & cb) >= 255u) {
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
                        if (a >= 252u) {
                            *fp = tex_px[ti];
                            *zp = zval;
                        } else if (a > 0u) {
                            *fp = blend_rgb565_a8(tex_px[ti], *fp, a);
                            if (a >= 128u) *zp = zval;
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
                        if (static_cast<uint32_t>(tx) > rp.w_mask) tx = (tx < 0) ? 0 : static_cast<int32_t>(rp.w_mask);
                    } else {
                        tx = static_cast<int32_t>(static_cast<uint32_t>(tx) & rp.w_mask);
                    }
                    if (rp.clamp_t) {
                        if (static_cast<uint32_t>(ty) > rp.h_mask) ty = (ty < 0) ? 0 : static_cast<int32_t>(rp.h_mask);
                    } else {
                        ty = static_cast<int32_t>(static_cast<uint32_t>(ty) & rp.h_mask);
                    }
                    ti = (static_cast<size_t>(ty) << rp.w_shift) | static_cast<size_t>(tx);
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
                if (rp.tex_alpha) {
                    tex_a = rp.tex_alpha[ti];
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
                uint16_t tc = rp.tex_px[ti];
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
                uint16_t bg = fb_row[x];
                uint32_t r = ((bg >> 11) & 0x1Fu) + ((color >> 11) & 0x1Fu);
                uint32_t g = ((bg >> 5) & 0x3Fu) + ((color >> 5) & 0x3Fu);
                uint32_t b = (bg & 0x1Fu) + (color & 0x1Fu);
                if (r > 31u) r = 31u;
                if (g > 63u) g = 63u;
                if (b > 31u) b = 31u;
                fb_row[x] = static_cast<uint16_t>((r << 11) | (g << 5) | b);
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

inline void raster_span(const RasterParams &rp, int32_t y, int32_t persp_shift, const EdgeDDA &ea, const EdgeDDA &eb) {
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

    int64_t span_q16 = R->x - L->x;
    int32_t span_q4 = (span_q16 >= 4096LL) ? static_cast<int32_t>((span_q16 + 2048LL) >> 12) : 0;

    if (rem == 1 || span_q4 <= 0) {
        int32_t cur_z = L->z;
        int32_t cur_r = rp.need_rgb ? (L->r >> 8) : 65280;
        int32_t cur_g = rp.need_rgb ? (L->g >> 8) : 65280;
        int32_t cur_b = rp.need_rgb ? (L->b >> 8) : 65280;
        int32_t cur_u = 0;
        int32_t cur_v = 0;
        if (rp.has_tex) {
            if (persp_shift != 0) {
                eval_persp_uv(L->uq, L->vq, L->q24, cur_u, cur_v);
            } else {
                cur_u = L->u;
                cur_v = L->v;
            }
        }
        draw_affine_chunk(rp, fb_row, zb_row, x_start, rem, cur_z, 0, cur_u, 0, cur_v, 0,
                          true, cur_r, 0, cur_g, 0, cur_b, 0);
        return;
    }

    uint32_t inv_s = (span_q4 < RCP_LUT_SIZE) ? g_rcp_q20[span_q4] : 0u;
    int64_t pre_x_q4 = (((static_cast<int64_t>(x_start) << 16) + 32768LL) - L->x) >> 12;
    if (pre_x_q4 < 0) pre_x_q4 = 0;

    int32_t dz = (rp.fast_path == 3) ? 0 : div_step_q20((static_cast<int64_t>(R->z) - static_cast<int64_t>(L->z)) << 4, span_q4, inv_s);
    int32_t cur_z = L->z + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(dz) * pre_x_q4) >> 4) : 0);

    bool flat_rgb = !rp.need_rgb || (L->r == R->r && L->g == R->g && L->b == R->b);
    int32_t dr = flat_rgb ? 0 : div_step_q20(((static_cast<int64_t>(R->r) - static_cast<int64_t>(L->r)) >> 8) << 4, span_q4, inv_s);
    int32_t dg = flat_rgb ? 0 : div_step_q20(((static_cast<int64_t>(R->g) - static_cast<int64_t>(L->g)) >> 8) << 4, span_q4, inv_s);
    int32_t db = flat_rgb ? 0 : div_step_q20(((static_cast<int64_t>(R->b) - static_cast<int64_t>(L->b)) >> 8) << 4, span_q4, inv_s);
    int32_t cur_r = rp.need_rgb ? ((L->r >> 8) + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(dr) * pre_x_q4) >> 4) : 0)) : 65280;
    int32_t cur_g = rp.need_rgb ? ((L->g >> 8) + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(dg) * pre_x_q4) >> 4) : 0)) : 65280;
    int32_t cur_b = rp.need_rgb ? ((L->b >> 8) + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(db) * pre_x_q4) >> 4) : 0)) : 65280;

    if (persp_shift == 0) {
        int32_t du = 0;
        int32_t dv = 0;
        int32_t cur_u = 0;
        int32_t cur_v = 0;
        if (rp.has_tex) {
            du = div_step_q20((static_cast<int64_t>(R->u) - static_cast<int64_t>(L->u)) << 4, span_q4, inv_s);
            dv = div_step_q20((static_cast<int64_t>(R->v) - static_cast<int64_t>(L->v)) << 4, span_q4, inv_s);
            cur_u = L->u + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(du) * pre_x_q4) >> 4) : 0);
            cur_v = L->v + ((pre_x_q4 > 0) ? static_cast<int32_t>((static_cast<int64_t>(dv) * pre_x_q4) >> 4) : 0);
        }
        draw_affine_chunk(rp, fb_row, zb_row, x_start, rem, cur_z, dz, cur_u, du, cur_v, dv,
                          flat_rgb, cur_r, dr, cur_g, dg, cur_b, db);
        return;
    }

    /* Quake-style 16/32-pixel perspective-correct subspans (division-free via CLZ + Newton-Raphson) */
    int64_t duq = div_step64_q20((R->uq - L->uq) << 4, span_q4, inv_s);
    int64_t dvq = div_step64_q20((R->vq - L->vq) << 4, span_q4, inv_s);
    int32_t dq24 = div_step_q20((static_cast<int64_t>(R->q24) - static_cast<int64_t>(L->q24)) << 4, span_q4, inv_s);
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
        draw_affine_chunk(rp, fb_row, zb_row, x, step, cur_z, dz, u0, du_sub, v0, dv_sub,
                          flat_rgb, cur_r, dr, cur_g, dg, cur_b, db);
        u0 = u1;
        v0 = v1;
        x += step;
        rem -= step;
        cur_z += dz << persp_shift;
        if (!flat_rgb) {
            cur_r += dr << persp_shift;
            cur_g += dg << persp_shift;
            cur_b += db << persp_shift;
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
        draw_affine_chunk(rp, fb_row, zb_row, x, rem, cur_z, dz, u0, du_sub, v0, dv_sub,
                          flat_rgb, cur_r, dr, cur_g, dg, cur_b, db);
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

    int32_t persp_shift = 0;
    if (rp.has_tex && (w_min > 0) && ((w_max - w_min) > (w_min >> 3))) {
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
            raster_span(rp, y, persp_shift, long_edge, upper_edge);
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
            raster_span(rp, y, persp_shift, long_edge, lower_edge);
            edge_step(long_edge, rp.has_tex, persp, rp.need_rgb);
            edge_step(lower_edge, rp.has_tex, persp, rp.need_rgb);
        }
    }
}

struct TransformCtx {
    const int32_t *mvp;
    const int32_t *model_q16;
    const int32_t *pos;
    const int32_t *uv;
    const uint32_t *col;
    const int16_t *nrm;
    int32_t half_w, half_h;
    int32_t cx, cy;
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
    uint32_t cw = static_cast<uint32_t>(c.w);
    int lz = __builtin_clz(cw);
    uint32_t inv_w = static_cast<uint32_t>((1ULL << (61 - lz)) / cw);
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
            if (tc.model_q16) {
                const int32_t *mm = tc.model_q16;
                int32_t wx = static_cast<int32_t>((static_cast<int64_t>(mm[0]) * nx + static_cast<int64_t>(mm[4]) * ny + static_cast<int64_t>(mm[8]) * nz) >> 16);
                int32_t wy = static_cast<int32_t>((static_cast<int64_t>(mm[1]) * nx + static_cast<int64_t>(mm[5]) * ny + static_cast<int64_t>(mm[9]) * nz) >> 16);
                int32_t wz = static_cast<int32_t>((static_cast<int64_t>(mm[2]) * nx + static_cast<int64_t>(mm[6]) * ny + static_cast<int64_t>(mm[10]) * nz) >> 16);
                nx = wx; ny = wy; nz = wz;
            }
            int32_t dot = (nx * tc.ldx + ny * tc.ldy + nz * tc.ldz) >> 20;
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
    if (!src || !src->rgb565 || src->width <= 0 || src->height <= 0 || crop_w <= 0 || crop_h <= 0) {
        for (int32_t dy = vy0; dy < vy1; dy++) {
            uint16_t *row = dst->rgb565 + static_cast<size_t>(dy) * static_cast<size_t>(dst->width);
            for (int32_t dx = vx0; dx < vx1; dx++) row[dx] = bg_c565;
        }
        if (prof) midp_profile_add_3d(midp_plat_ticks_ms() - t0, 0u, 0u);
        return;
    }

    int32_t vp_w = g_ctx.vp_w > 0 ? g_ctx.vp_w : 1;
    int32_t vp_h = g_ctx.vp_h > 0 ? g_ctx.vp_h : 1;

    /* Fast path: 1:1 unclipped opaque background copy (e.g. MeCraft sky gradient) */
    if (!src->alpha && crop_x == 0 && crop_y == 0 &&
        crop_w == vp_w && crop_h == vp_h &&
        vx0 >= g_ctx.vp_x && vy0 >= g_ctx.vp_y &&
        (vx1 - g_ctx.vp_x) <= src->width && (vy1 - g_ctx.vp_y) <= src->height) {
        int32_t span = vx1 - vx0;
        int32_t sx0 = vx0 - g_ctx.vp_x;
        for (int32_t dy = vy0; dy < vy1; dy++) {
            int32_t sy = dy - g_ctx.vp_y;
            uint16_t *dst_row = dst->rgb565 + static_cast<size_t>(dy) * static_cast<size_t>(dst->width) + vx0;
            const uint16_t *src_row = src->rgb565 + static_cast<size_t>(sy) * static_cast<size_t>(src->width) + sx0;
            memcpy(dst_row, src_row, static_cast<size_t>(span) * sizeof(uint16_t));
        }
        if (prof) midp_profile_add_3d(midp_plat_ticks_ms() - t0, 0u, 0u);
        return;
    }

    const int32_t REPEAT_MODE = 33;
    for (int32_t dy = vy0; dy < vy1; dy++) {
        int32_t sy = crop_y + static_cast<int32_t>((static_cast<int64_t>(dy - g_ctx.vp_y) * crop_h) / vp_h);
        if (mode_y == REPEAT_MODE) {
            sy %= src->height;
            if (sy < 0) sy += src->height;
        }
        uint16_t *dst_row = dst->rgb565 + static_cast<size_t>(dy) * static_cast<size_t>(dst->width);
        if (sy < 0 || sy >= src->height) {
            for (int32_t dx = vx0; dx < vx1; dx++) dst_row[dx] = bg_c565;
            continue;
        }
        const uint16_t *src_row = src->rgb565 + static_cast<size_t>(sy) * static_cast<size_t>(src->width);
        const uint8_t *src_a = src->alpha ? (src->alpha + static_cast<size_t>(sy) * static_cast<size_t>(src->width)) : nullptr;
        for (int32_t dx = vx0; dx < vx1; dx++) {
            int32_t sx = crop_x + static_cast<int32_t>((static_cast<int64_t>(dx - g_ctx.vp_x) * crop_w) / vp_w);
            if (mode_x == REPEAT_MODE) {
                sx %= src->width;
                if (sx < 0) sx += src->width;
            }
            if (sx < 0 || sx >= src->width) {
                dst_row[dx] = bg_c565;
            } else if (!src_a || src_a[sx] >= 252u) {
                dst_row[dx] = src_row[sx];
            } else if (src_a[sx] == 0u) {
                dst_row[dx] = bg_c565;
            } else {
                dst_row[dx] = blend_rgb565_a8(src_row[sx], bg_c565, src_a[sx]);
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

    const MidpImage *tex = (tex_img_handle > 0) ? midp_image_get(tex_img_handle) : nullptr;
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
    rp.tex_px = rp.has_tex ? tex->rgb565 : nullptr;
    rp.tex_alpha = rp.has_tex ? tex->alpha : nullptr;
    rp.tex_w = rp.has_tex ? tex->width : 0;
    rp.tex_h = rp.has_tex ? tex->height : 0;
    rp.tex_pot = rp.has_tex && ((rp.tex_w & (rp.tex_w - 1)) == 0) && ((rp.tex_h & (rp.tex_h - 1)) == 0);
    rp.w_mask = static_cast<uint32_t>(rp.tex_w - 1);
    rp.h_mask = static_cast<uint32_t>(rp.tex_h - 1);
    rp.w_shift = 0;
    if (rp.tex_pot) {
        while ((1 << rp.w_shift) < rp.tex_w) rp.w_shift++;
    }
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
    if (rp.tex_pot &&
        blend_mode != MIDP_3D_BLEND_ADD &&
        blend_mode != MIDP_3D_BLEND_HALF &&
        blend_mode != MIDP_3D_BLEND_SUB) {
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
        } else if (rp.z_test && rp.z_write && rp.zbuf) {
            if (!rp.need_rgb && !rp.tex_alpha) {
                rp.fast_path = 8;
            } else if (rp.tex_alpha && blend_mode == MIDP_3D_BLEND_ALPHA) {
                rp.fast_path = 9;
            }
        }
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
    tc.model_q16 = static_cast<const int32_t *>(model_q16);
    tc.pos = static_cast<const int32_t *>(pos_xyz_q16);
    tc.uv = static_cast<const int32_t *>(uv_q16);
    tc.col = static_cast<const uint32_t *>(colors_argb);
    tc.nrm = static_cast<const int16_t *>(norms_q14);
    tc.half_w = g_ctx.vp_w >> 1;
    tc.half_h = g_ctx.vp_h >> 1;
    tc.cx = g_ctx.vp_x + tc.half_w;
    tc.cy = g_ctx.vp_y + tc.half_h;
    tc.tex_w = rp.tex_w;
    tc.tex_h = rp.tex_h;
    tc.w_near = w_near;
    tc.has_uv = (tc.uv != nullptr && rp.has_tex);
    tc.need_vcolor = rp.need_rgb;
    tc.do_light = (rp.need_rgb && g_ctx.lighting_enabled && tc.nrm != nullptr);
    tc.ldx = g_ctx.light_dx >> 2;
    tc.ldy = g_ctx.light_dy >> 2;
    tc.ldz = g_ctx.light_dz >> 2;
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

        emit_screen_triangle(rp, cy0, cy1, cx0, cx1, cull_mode, sv[0], sv[1], sv[2]);
    }
    if (prof) {
        midp_profile_add_3d(midp_plat_ticks_ms() - t0, 1u, static_cast<uint32_t>(index_count / 3));
    }
}

} // extern "C"
