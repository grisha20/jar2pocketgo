#include "midp_gfx.h"
#include "../core/midp_core.h"
#include "../input/midp_input.h"
#include "../platform/midp_platform.h"

#include <stdio.h>
#include <string.h>

extern bool midp_image_init_screen(int32_t w, int32_t h);
extern void midp_image_shutdown_all(void);
extern uint8_t midp_core_debug_hud_enabled(void);
extern void midp_hw_draw_text(uint16_t *hw_fb, int32_t hw_w, int32_t hw_h,
                              int32_t x, int32_t y, const char *ascii, uint16_t color);

static uint16_t g_hw_fb[MIDP_HW_WIDTH * MIDP_HW_HEIGHT];
static int32_t g_virt_w = 240;
static int32_t g_virt_h = 320;
static MidpScaleMode g_scale_mode = MIDP_SCALE_FIT;

/* Stage 3 LUT scaling tables (zero division per pixel) */
static uint16_t g_lut_x[MIDP_HW_WIDTH];
static uint16_t g_lut_x1[MIDP_HW_WIDTH];
static uint16_t g_lut_y[MIDP_HW_HEIGHT];
static uint16_t g_lut_y1[MIDP_HW_HEIGHT];
static int32_t g_dst_x0 = 0;
static int32_t g_dst_y0 = 0;
static int32_t g_dst_w = MIDP_HW_WIDTH;
static int32_t g_dst_h = MIDP_HW_HEIGHT;
static bool g_lut_dirty = true;
static int32_t g_border_clear_frames = 2;
static bool g_prev_overlay_open = false;
static uint8_t g_prev_debug_hud = 0;
static bool g_prev_staged = false;

static inline uint32_t pack_pair16(uint16_t a, uint16_t b) {
    return (uint32_t)a | ((uint32_t)b << 16);
}

static inline void store_tile8x8(uint16_t *dst_fb, int32_t by, int32_t bx, const uint16_t tile[8][8]) {
    uint32_t *drow = (uint32_t *)(dst_fb + (size_t)by * MIDP_HW_WIDTH + (size_t)bx);
    for (int32_t c = 0; c < 8; c++) {
        const uint16_t *tr = tile[c];
        drow[0] = pack_pair16(tr[0], tr[1]);
        drow[1] = pack_pair16(tr[2], tr[3]);
        drow[2] = pack_pair16(tr[4], tr[5]);
        drow[3] = pack_pair16(tr[6], tr[7]);
        drow += (MIDP_HW_WIDTH >> 1);
    }
}

/* Cache-friendly 8x8 tiled 90-deg CCW handheld rotation (bottom toward D-Pad at x=0, top at x=319)
   for native 240x320 -> 320x240: dst(x, y) = src(vx = y, vy = 319 - x) = src[(319 - x) * 240 + y]. */
static void blit_rot90_240x320_tiled(uint16_t *dst_fb, const uint16_t *src) {
    uint16_t tile[8][8];
    for (int32_t by = 0; by < 240; by += 8) {
        for (int32_t bx = 0; bx < 320; bx += 8) {
            const uint16_t *sp = src + (size_t)(312 - bx) * 240u + (size_t)by;
            for (int32_t r = 0; r < 8; r++) {
#if defined(__GNUC__) || defined(__clang__)
                __builtin_prefetch(sp + 480, 0, 0);
#endif
                for (int32_t c = 0; c < 8; c++) {
                    tile[c][7 - r] = sp[c];
                }
                sp += 240;
            }
            store_tile8x8(dst_fb, by, bx, tile);
        }
    }
}

static inline uint16_t avg_rgb565_fast(uint16_t a, uint16_t b) {
    /* Exact branchless 50/50 RGB565 average; avg(a, a) == a */
    return (uint16_t)((a & b) + (((a ^ b) & 0xF7DEu) >> 1));
}

static inline uint32_t luma_rgb565_fast(uint16_t p) {
    return (((uint32_t)p >> 10) & 0x3Eu) +
           (((uint32_t)p >> 5) & 0x3Fu) +
           (((uint32_t)p & 0x1Fu) << 1);
}

static inline uint16_t downscale_pair_565(uint16_t a, uint16_t b) {
    /* 75% brighter + 25% darker: keeps thin 1px bitmap font strokes bright on dark/red bars
       without blowing out smooth 3D shading */
    if (a == b) return a;
    uint16_t mid = avg_rgb565_fast(a, b);
    uint16_t hi = (luma_rgb565_fast(a) >= luma_rgb565_fast(b)) ? a : b;
    return avg_rgb565_fast(mid, hi);
}

static void rebuild_scale_luts(void) {
    g_lut_dirty = false;
    g_border_clear_frames = 2;
    int32_t src_w = (g_scale_mode == MIDP_SCALE_ROTATE90) ? g_virt_h : g_virt_w;
    int32_t src_h = (g_scale_mode == MIDP_SCALE_ROTATE90) ? g_virt_w : g_virt_h;
    if (src_w <= 0) src_w = 1;
    if (src_h <= 0) src_h = 1;

    if (g_scale_mode == MIDP_SCALE_CENTER) {
        g_dst_w = (src_w < MIDP_HW_WIDTH) ? src_w : MIDP_HW_WIDTH;
        g_dst_h = (src_h < MIDP_HW_HEIGHT) ? src_h : MIDP_HW_HEIGHT;
        g_dst_x0 = (MIDP_HW_WIDTH - g_dst_w) >> 1;
        g_dst_y0 = (MIDP_HW_HEIGHT - g_dst_h) >> 1;
        int32_t sx_off = (src_w > MIDP_HW_WIDTH) ? ((src_w - MIDP_HW_WIDTH) >> 1) : 0;
        int32_t sy_off = (src_h > MIDP_HW_HEIGHT) ? ((src_h - MIDP_HW_HEIGHT) >> 1) : 0;
        for (int32_t x = 0; x < g_dst_w; x++) {
            g_lut_x[x] = (uint16_t)(sx_off + x);
            g_lut_x1[x] = g_lut_x[x];
        }
        for (int32_t y = 0; y < g_dst_h; y++) {
            g_lut_y[y] = (uint16_t)(sy_off + y);
            g_lut_y1[y] = g_lut_y[y];
        }
        return;
    }

    if (g_scale_mode == MIDP_SCALE_FIT || g_scale_mode == MIDP_SCALE_ROTATE90) {
        if (src_w * MIDP_HW_HEIGHT <= MIDP_HW_WIDTH * src_h) {
            g_dst_h = MIDP_HW_HEIGHT;
            g_dst_w = (src_w * MIDP_HW_HEIGHT) / src_h;
        } else {
            g_dst_w = MIDP_HW_WIDTH;
            g_dst_h = (src_h * MIDP_HW_WIDTH) / src_w;
        }
        if (g_dst_w < 1) g_dst_w = 1;
        if (g_dst_h < 1) g_dst_h = 1;
        g_dst_x0 = (MIDP_HW_WIDTH - g_dst_w) >> 1;
        g_dst_y0 = (MIDP_HW_HEIGHT - g_dst_h) >> 1;
    } else {
        /* MIDP_SCALE_STRETCH */
        g_dst_x0 = 0;
        g_dst_y0 = 0;
        g_dst_w = MIDP_HW_WIDTH;
        g_dst_h = MIDP_HW_HEIGHT;
    }

    for (int32_t x = 0; x < g_dst_w; x++) {
        int32_t s0 = (x * src_w) / g_dst_w;
        int32_t s1 = (((x + 1) * src_w) / g_dst_w) - 1;
        if (s1 < s0) s1 = s0;
        if (s1 >= src_w) s1 = src_w - 1;
        g_lut_x[x] = (uint16_t)s0;
        g_lut_x1[x] = (uint16_t)s1;
    }
    for (int32_t y = 0; y < g_dst_h; y++) {
        int32_t s0 = (y * src_h) / g_dst_h;
        int32_t s1 = (((y + 1) * src_h) / g_dst_h) - 1;
        if (s1 < s0) s1 = s0;
        if (s1 >= src_h) s1 = src_h - 1;
        g_lut_y[y] = (uint16_t)s0;
        g_lut_y1[y] = (uint16_t)s1;
    }
}

bool midp_gfx_init(int32_t virtual_w, int32_t virtual_h, MidpScaleMode scale_mode) {
    g_virt_w = (virtual_w > 0) ? virtual_w : 240;
    g_virt_h = (virtual_h > 0) ? virtual_h : 320;
    g_scale_mode = scale_mode;
    g_lut_dirty = true;
    g_border_clear_frames = 2;
    g_prev_overlay_open = false;
    g_prev_debug_hud = 0;
    memset(g_hw_fb, 0, sizeof(g_hw_fb));
    return midp_image_init_screen(g_virt_w, g_virt_h);
}

void midp_gfx_shutdown(void) {
    midp_image_shutdown_all();
}

void midp_gfx_set_scale_mode(MidpScaleMode mode) {
    if (g_scale_mode != mode) {
        g_scale_mode = mode;
        g_lut_dirty = true;
    }
}

MidpScaleMode midp_gfx_get_scale_mode(void) {
    return g_scale_mode;
}

int32_t midp_gfx_virtual_width(void) { return g_virt_w; }
int32_t midp_gfx_virtual_height(void) { return g_virt_h; }

static void draw_debug_hud(uint16_t *hw_fb) {
    if (!midp_core_debug_hud_enabled()) return;
    MidpRuntimeStats st;
    midp_stats_get(&st);
    char line[96];
    snprintf(line, sizeof(line), "FPS:%u.%u IMG:%uK(%u) JVM:%u/%uK T:%u",
             st.fps_x10 / 10u, st.fps_x10 % 10u,
             st.native_image_bytes >> 10, st.native_image_count,
             st.java_heap_used_bytes >> 10, st.java_heap_max_bytes >> 10,
             st.active_threads);

    for (int32_t y = 0; y < 10; y++) {
        for (int32_t x = 0; x < MIDP_HW_WIDTH; x++) {
            uint16_t p = hw_fb[y * MIDP_HW_WIDTH + x];
            hw_fb[y * MIDP_HW_WIDTH + x] = (uint16_t)((p & 0xF7DEu) >> 1);
        }
    }
    midp_hw_draw_text(hw_fb, MIDP_HW_WIDTH, MIDP_HW_HEIGHT, 4, 1, line, 0xFFE0u);
}

void midp_gfx_present(void) {
    const MidpImage *scr = midp_image_get(0);
    if (!scr || !scr->rgb565) return;
    bool prof = midp_profile_enabled();
    uint32_t t0 = prof ? midp_plat_ticks_ms() : 0u;
    if (g_lut_dirty) rebuild_scale_luts();

    int32_t lock_pitch = 0;
    uint16_t *locked_fb = midp_plat_lock_fb(&lock_pitch);
    bool direct_fb = (locked_fb != NULL && lock_pitch == MIDP_HW_WIDTH);
    if (locked_fb != NULL && !direct_fb) {
        midp_plat_unlock_and_flip();
    }
    bool overlay_open = midp_overlay_is_open();
    uint8_t dbg_hud = midp_core_debug_hud_enabled();
    bool is_rot90_fast = (g_scale_mode == MIDP_SCALE_ROTATE90 &&
                          g_virt_w == 240 && g_virt_h == 320 &&
                          g_dst_x0 == 0 && g_dst_y0 == 0 &&
                          g_dst_w == MIDP_HW_WIDTH && g_dst_h == MIDP_HW_HEIGHT);
    bool is_1to1 = (g_scale_mode != MIDP_SCALE_ROTATE90 &&
                    g_dst_x0 == 0 && g_dst_y0 == 0 &&
                    g_dst_w == MIDP_HW_WIDTH && g_dst_h == MIDP_HW_HEIGHT &&
                    g_virt_w == MIDP_HW_WIDTH && g_virt_h == MIDP_HW_HEIGHT);
    bool stage_in_hw_fb = direct_fb && (is_rot90_fast || overlay_open || (dbg_hud && !is_1to1));
    uint16_t *dst_fb = (direct_fb && !stage_in_hw_fb) ? locked_fb : g_hw_fb;

    bool has_borders = (g_dst_x0 > 0 || g_dst_y0 > 0 || g_dst_w < MIDP_HW_WIDTH || g_dst_h < MIDP_HW_HEIGHT);
    if ((g_prev_overlay_open && !overlay_open) || (g_prev_debug_hud && !dbg_hud) ||
        (stage_in_hw_fb != g_prev_staged)) {
        g_border_clear_frames = 2;
    }
    if (has_borders && g_border_clear_frames > 0) {
        uint32_t *fb32 = (uint32_t *)dst_fb;
        int32_t words = (MIDP_HW_WIDTH * MIDP_HW_HEIGHT) >> 1;
        for (int32_t i = 0; i < words; i++) fb32[i] = 0;
        g_border_clear_frames--;
    } else if (has_borders && dbg_hud && g_dst_x0 > 0) {
        int32_t right_x = g_dst_x0 + g_dst_w;
        for (int32_t y = 0; y < 10; y++) {
            uint16_t *row = dst_fb + (size_t)y * MIDP_HW_WIDTH;
            memset(row, 0, (size_t)g_dst_x0 * sizeof(uint16_t));
            if (right_x < MIDP_HW_WIDTH) {
                memset(row + right_x, 0, (size_t)(MIDP_HW_WIDTH - right_x) * sizeof(uint16_t));
            }
        }
    }
    g_prev_overlay_open = overlay_open;
    g_prev_debug_hud = dbg_hud;
    g_prev_staged = stage_in_hw_fb;

    bool hud_drawn = false;
    if (g_scale_mode == MIDP_SCALE_ROTATE90) {
        if (is_rot90_fast) {
            /* Reads directly into dst_fb (= g_hw_fb when direct_fb) so HUD/overlay composite before /dev/fb0 push */
            blit_rot90_240x320_tiled(dst_fb, scr->rgb565);
        } else {
            /* Vertical handheld rotation (bottom at D-Pad x=0): hw (x, y) reads virtual (sy, virt_h - 1 - sx) */
            for (int32_t y = 0; y < g_dst_h; y++) {
                int32_t vx = (int32_t)g_lut_y[y];
                if (vx < 0) vx = 0;
                if (vx >= g_virt_w) vx = g_virt_w - 1;
                uint16_t *dst_row = dst_fb + (size_t)(g_dst_y0 + y) * MIDP_HW_WIDTH + (size_t)g_dst_x0;
                for (int32_t x = 0; x < g_dst_w; x++) {
                    int32_t vy = g_virt_h - 1 - (int32_t)g_lut_x[x];
                    if (vy < 0) vy = 0;
                    if (vy >= g_virt_h) vy = g_virt_h - 1;
                    dst_row[x] = scr->rgb565[(size_t)vy * (size_t)g_virt_w + (size_t)vx];
                }
            }
        }
    } else if (is_1to1) {
        if (direct_fb && dbg_hud && !overlay_open) {
            /* Composite only the top 10 HUD rows in cached RAM to avoid scanout flicker and DMA-RAM reads */
            size_t hud_px = (size_t)MIDP_HW_WIDTH * 10u;
            size_t hud_bytes = hud_px * sizeof(uint16_t);
            size_t rest_bytes = (size_t)MIDP_HW_WIDTH * (size_t)(MIDP_HW_HEIGHT - 10) * sizeof(uint16_t);
            memcpy(g_hw_fb, scr->rgb565, hud_bytes);
            draw_debug_hud(g_hw_fb);
            memcpy(locked_fb, g_hw_fb, hud_bytes);
            memcpy(locked_fb + hud_px, scr->rgb565 + hud_px, rest_bytes);
            hud_drawn = true;
        } else {
            memcpy(dst_fb, scr->rgb565, (size_t)MIDP_HW_WIDTH * (size_t)MIDP_HW_HEIGHT * sizeof(uint16_t));
        }
    } else if (g_scale_mode != MIDP_SCALE_CENTER &&
               (g_dst_w < g_virt_w || g_dst_h < g_virt_h)) {
        /* Fast integer 2x2 contrast-preserving downscale so 1px bitmap fonts never fade/drop */
        for (int32_t y = 0; y < g_dst_h; y++) {
            uint16_t sy0 = g_lut_y[y];
            uint16_t sy1 = g_lut_y1[y];
            const uint16_t *src_row0 = scr->rgb565 + (size_t)sy0 * (size_t)g_virt_w;
            uint16_t *dst_row = dst_fb + (size_t)(g_dst_y0 + y) * MIDP_HW_WIDTH + (size_t)g_dst_x0;
            if (sy0 == sy1) {
                for (int32_t x = 0; x < g_dst_w; x++) {
                    uint16_t sx0 = g_lut_x[x];
                    uint16_t sx1 = g_lut_x1[x];
                    uint16_t p0 = src_row0[sx0];
                    dst_row[x] = (sx0 == sx1) ? p0 : downscale_pair_565(p0, src_row0[sx1]);
                }
            } else {
                const uint16_t *src_row1 = scr->rgb565 + (size_t)sy1 * (size_t)g_virt_w;
                for (int32_t x = 0; x < g_dst_w; x++) {
                    uint16_t sx0 = g_lut_x[x];
                    uint16_t sx1 = g_lut_x1[x];
                    if (sx0 == sx1) {
                        dst_row[x] = downscale_pair_565(src_row0[sx0], src_row1[sx0]);
                    } else {
                        uint16_t top = downscale_pair_565(src_row0[sx0], src_row0[sx1]);
                        uint16_t bot = downscale_pair_565(src_row1[sx0], src_row1[sx1]);
                        dst_row[x] = downscale_pair_565(top, bot);
                    }
                }
            }
        }
    } else {
        for (int32_t y = 0; y < g_dst_h; y++) {
            uint16_t sy = g_lut_y[y];
            const uint16_t *src_row = scr->rgb565 + (size_t)sy * (size_t)g_virt_w;
            uint16_t *dst_row = dst_fb + (size_t)(g_dst_y0 + y) * MIDP_HW_WIDTH + (size_t)g_dst_x0;
            if (g_dst_w == g_virt_w && g_lut_x[0] == 0 && g_lut_x[g_dst_w - 1] == g_virt_w - 1) {
                memcpy(dst_row, src_row, (size_t)g_dst_w * sizeof(uint16_t));
            } else {
                for (int32_t x = 0; x < g_dst_w; x++) {
                    dst_row[x] = src_row[g_lut_x[x]];
                }
            }
        }
    }

    if (!hud_drawn) {
        draw_debug_hud(dst_fb);
    }
    if (overlay_open) {
        midp_overlay_render(dst_fb, MIDP_HW_WIDTH, MIDP_HW_HEIGHT);
    }
    uint32_t tb0 = prof ? midp_plat_ticks_ms() : 0u;
    if (direct_fb) {
        if (stage_in_hw_fb) {
            memcpy(locked_fb, g_hw_fb, (size_t)MIDP_HW_WIDTH * (size_t)MIDP_HW_HEIGHT * sizeof(uint16_t));
        }
        midp_plat_unlock_and_flip();
    } else {
        midp_plat_blit_rgb565(g_hw_fb, MIDP_HW_WIDTH, MIDP_HW_HEIGHT);
    }
    if (prof) {
        uint32_t t1 = midp_plat_ticks_ms();
        midp_profile_add_present(t1 - t0, t1 - tb0);
    }
}

uint16_t *midp_gfx_hw_framebuffer(void) {
    return g_hw_fb;
}

bool midp_gfx_dump_bmp(const char *path) {
    if (!path) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;

    uint32_t row_bytes = MIDP_HW_WIDTH * 3u;
    uint32_t img_size = row_bytes * MIDP_HW_HEIGHT;
    uint32_t file_size = 54u + img_size;
    uint8_t hdr[54];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B'; hdr[1] = 'M';
    hdr[2] = (uint8_t)(file_size & 0xFFu);
    hdr[3] = (uint8_t)((file_size >> 8) & 0xFFu);
    hdr[4] = (uint8_t)((file_size >> 16) & 0xFFu);
    hdr[5] = (uint8_t)((file_size >> 24) & 0xFFu);
    hdr[10] = 54u;
    hdr[14] = 40u;
    hdr[18] = (uint8_t)(MIDP_HW_WIDTH & 0xFFu);
    hdr[19] = (uint8_t)((MIDP_HW_WIDTH >> 8) & 0xFFu);
    hdr[22] = (uint8_t)(MIDP_HW_HEIGHT & 0xFFu);
    hdr[23] = (uint8_t)((MIDP_HW_HEIGHT >> 8) & 0xFFu);
    hdr[26] = 1u;
    hdr[28] = 24u;
    fwrite(hdr, 1, sizeof(hdr), f);

    uint8_t row[MIDP_HW_WIDTH * 3];
    for (int32_t y = MIDP_HW_HEIGHT - 1; y >= 0; y--) {
        const uint16_t *src = g_hw_fb + (size_t)y * MIDP_HW_WIDTH;
        for (int32_t x = 0; x < MIDP_HW_WIDTH; x++) {
            uint16_t p = src[x];
            uint8_t r = (uint8_t)(((p >> 11) & 0x1Fu) * 255u / 31u);
            uint8_t g = (uint8_t)(((p >> 5) & 0x3Fu) * 255u / 63u);
            uint8_t b = (uint8_t)((p & 0x1Fu) * 255u / 31u);
            row[x * 3 + 0] = b;
            row[x * 3 + 1] = g;
            row[x * 3 + 2] = r;
        }
        fwrite(row, 1, sizeof(row), f);
    }
    fclose(f);
    return true;
}
