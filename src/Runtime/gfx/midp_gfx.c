#include "midp_gfx.h"
#include "../core/midp_core.h"
#include "../input/midp_input.h"
#include "../platform/midp_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern MidpImage *midp_image_slot_mut(int32_t handle);
extern bool midp_image_init_screen(int32_t w, int32_t h);
extern void midp_image_shutdown_all(void);
extern uint8_t midp_core_debug_hud_enabled(void);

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

static void effective_clip(const MidpGraphics *g, const MidpImage *dst,
                           int32_t *out_x0, int32_t *out_y0,
                           int32_t *out_x1, int32_t *out_y1) {
    int32_t x0 = g->clip_x;
    int32_t y0 = g->clip_y;
    int32_t x1 = g->clip_x + g->clip_w;
    int32_t y1 = g->clip_y + g->clip_h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > dst->width) x1 = dst->width;
    if (y1 > dst->height) y1 = dst->height;
    *out_x0 = x0; *out_y0 = y0; *out_x1 = x1; *out_y1 = y1;
}

void midp_gfx_put_pixel_clipped(const MidpGraphics *g, int32_t x, int32_t y, uint16_t color) {
    MidpImage *dst = midp_image_slot_mut(g ? g->image_handle : -1);
    if (!dst || !dst->is_mutable) return;
    int32_t cx0, cy0, cx1, cy1;
    effective_clip(g, dst, &cx0, &cy0, &cx1, &cy1);
    if (x >= cx0 && x < cx1 && y >= cy0 && y < cy1) {
        dst->rgb565[(size_t)y * (size_t)dst->width + (size_t)x] = color;
    }
}

void midp_graphics_reset(MidpGraphics *g, int32_t image_handle) {
    if (!g) return;
    const MidpImage *dst = midp_image_get(image_handle);
    g->image_handle = image_handle;
    g->tx = 0;
    g->ty = 0;
    g->clip_x = 0;
    g->clip_y = 0;
    g->clip_w = dst ? dst->width : g_virt_w;
    g->clip_h = dst ? dst->height : g_virt_h;
    g->argb = 0xFF000000u;
    g->rgb565 = 0x0000u;
    g->stroke_style = MIDP_SOLID;
    g->font_size = MIDP_FONT_MEDIUM;
}

void midp_graphics_set_color(MidpGraphics *g, uint32_t rgb) {
    if (!g) return;
    g->argb = 0xFF000000u | (rgb & 0x00FFFFFFu);
    g->rgb565 = midp_argb_to_565(g->argb);
}

void midp_graphics_set_clip(MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!g) return;
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    g->clip_x = x + g->tx;
    g->clip_y = y + g->ty;
    g->clip_w = w;
    g->clip_h = h;
}

void midp_graphics_clip_rect(MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!g) return;
    int32_t nx0 = x + g->tx;
    int32_t ny0 = y + g->ty;
    int32_t nx1 = nx0 + ((w > 0) ? w : 0);
    int32_t ny1 = ny0 + ((h > 0) ? h : 0);
    int32_t ox0 = g->clip_x;
    int32_t oy0 = g->clip_y;
    int32_t ox1 = ox0 + g->clip_w;
    int32_t oy1 = oy0 + g->clip_h;
    if (nx0 > ox0) ox0 = nx0;
    if (ny0 > oy0) oy0 = ny0;
    if (nx1 < ox1) ox1 = nx1;
    if (ny1 < oy1) oy1 = ny1;
    g->clip_x = ox0;
    g->clip_y = oy0;
    g->clip_w = (ox1 > ox0) ? (ox1 - ox0) : 0;
    g->clip_h = (oy1 > oy0) ? (oy1 - oy0) : 0;
}

void midp_graphics_translate(MidpGraphics *g, int32_t dx, int32_t dy) {
    if (!g) return;
    g->tx += dx;
    g->ty += dy;
}

void midp_draw_line(const MidpGraphics *g, int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
    MidpImage *dst = midp_image_slot_mut(g ? g->image_handle : -1);
    if (!dst || !dst->is_mutable) return;

    int32_t cx0, cy0, cx1, cy1;
    effective_clip(g, dst, &cx0, &cy0, &cx1, &cy1);
    if (cx0 >= cx1 || cy0 >= cy1) return;

    x1 += g->tx; y1 += g->ty;
    x2 += g->tx; y2 += g->ty;

    int32_t dx = (x2 > x1) ? (x2 - x1) : (x1 - x2);
    int32_t dy = (y2 > y1) ? (y2 - y1) : (y1 - y2);
    int32_t sx = (x1 < x2) ? 1 : -1;
    int32_t sy = (y1 < y2) ? 1 : -1;
    int32_t err = dx - dy;
    int32_t step = 0;

    for (;;) {
        if (g->stroke_style == MIDP_SOLID || ((step & 2) == 0)) {
            if (x1 >= cx0 && x1 < cx1 && y1 >= cy0 && y1 < cy1) {
                dst->rgb565[(size_t)y1 * (size_t)dst->width + (size_t)x1] = g->rgb565;
            }
        }
        if (x1 == x2 && y1 == y2) break;
        int32_t e2 = err << 1;
        if (e2 > -dy) { err -= dy; x1 += sx; }
        if (e2 < dx)  { err += dx; y1 += sy; }
        step++;
    }
}

void midp_fill_rect(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (w <= 0 || h <= 0) return;
    MidpImage *dst = midp_image_slot_mut(g ? g->image_handle : -1);
    if (!dst || !dst->is_mutable) return;

    int32_t cx0, cy0, cx1, cy1;
    effective_clip(g, dst, &cx0, &cy0, &cx1, &cy1);

    int32_t x0 = x + g->tx;
    int32_t y0 = y + g->ty;
    int32_t x1 = x0 + w;
    int32_t y1 = y0 + h;
    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    if (x0 >= x1 || y0 >= y1) return;

    uint16_t col = g->rgb565;
    uint32_t col32 = ((uint32_t)col << 16) | col;
    int32_t span = x1 - x0;
    for (int32_t row = y0; row < y1; row++) {
        uint16_t *p = dst->rgb565 + (size_t)row * (size_t)dst->width + (size_t)x0;
        int32_t n = span;
        if (((uintptr_t)p & 2u) && n > 0) {
            *p++ = col;
            n--;
        }
        uint32_t *p32 = (uint32_t *)p;
        while (n >= 2) {
            *p32++ = col32;
            n -= 2;
        }
        p = (uint16_t *)p32;
        if (n > 0) *p = col;
    }
}

void midp_draw_rect(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (w < 0 || h < 0) return;
    midp_draw_line(g, x, y, x + w, y);
    midp_draw_line(g, x + w, y, x + w, y + h);
    midp_draw_line(g, x, y + h, x + w, y + h);
    midp_draw_line(g, x, y, x, y + h);
}

static void draw_hspan(MidpImage *dst, int32_t cx0, int32_t cx1,
                       int32_t y, int32_t x0, int32_t x1, uint16_t col) {
    if (x0 > x1) { int32_t t = x0; x0 = x1; x1 = t; }
    if (x0 < cx0) x0 = cx0;
    if (x1 >= cx1) x1 = cx1 - 1;
    if (x0 > x1) return;
    uint16_t *row = dst->rgb565 + (size_t)y * (size_t)dst->width;
    for (int32_t x = x0; x <= x1; x++) row[x] = col;
}

void midp_fill_triangle(const MidpGraphics *g, int32_t x1, int32_t y1,
                        int32_t x2, int32_t y2, int32_t x3, int32_t y3) {
    MidpImage *dst = midp_image_slot_mut(g ? g->image_handle : -1);
    if (!dst || !dst->is_mutable) return;

    int32_t cx0, cy0, cx1, cy1;
    effective_clip(g, dst, &cx0, &cy0, &cx1, &cy1);
    if (cx0 >= cx1 || cy0 >= cy1) return;

    x1 += g->tx; y1 += g->ty;
    x2 += g->tx; y2 += g->ty;
    x3 += g->tx; y3 += g->ty;

    if (y1 > y2) { int32_t t = y1; y1 = y2; y2 = t; t = x1; x1 = x2; x2 = t; }
    if (y2 > y3) { int32_t t = y2; y2 = y3; y3 = t; t = x2; x2 = x3; x3 = t; }
    if (y1 > y2) { int32_t t = y1; y1 = y2; y2 = t; t = x1; x1 = x2; x2 = t; }
    if (y1 == y3) {
        int32_t minx = x1 < x2 ? (x1 < x3 ? x1 : x3) : (x2 < x3 ? x2 : x3);
        int32_t maxx = x1 > x2 ? (x1 > x3 ? x1 : x3) : (x2 > x3 ? x2 : x3);
        if (y1 >= cy0 && y1 < cy1) draw_hspan(dst, cx0, cx1, y1, minx, maxx, g->rgb565);
        return;
    }

    int32_t total_h = y3 - y1;
    for (int32_t y = y1; y <= y3; y++) {
        if (y < cy0 || y >= cy1) continue;
        bool second = (y > y2) || (y2 == y1);
        int32_t seg_h = second ? (y3 - y2) : (y2 - y1);
        if (seg_h == 0) seg_h = 1;
        int32_t alpha_num = y - y1;
        int32_t beta_num = second ? (y - y2) : (y - y1);
        int32_t ax = x1 + ((x3 - x1) * alpha_num) / total_h;
        int32_t bx = second ? (x2 + ((x3 - x2) * beta_num) / seg_h)
                            : (x1 + ((x2 - x1) * beta_num) / seg_h);
        draw_hspan(dst, cx0, cx1, y, ax, bx, g->rgb565);
    }
}

void midp_draw_round_rect(const MidpGraphics *g, int32_t x, int32_t y,
                          int32_t w, int32_t h, int32_t arc_w, int32_t arc_h) {
    if (w < 0 || h < 0) return;
    int32_t rx = arc_w >> 1;
    int32_t ry = arc_h >> 1;
    if (rx <= 0 || ry <= 0) { midp_draw_rect(g, x, y, w, h); return; }
    if (rx * 2 > w) rx = w >> 1;
    if (ry * 2 > h) ry = h >> 1;
    midp_draw_line(g, x + rx, y, x + w - rx, y);
    midp_draw_line(g, x + rx, y + h, x + w - rx, y + h);
    midp_draw_line(g, x, y + ry, x, y + h - ry);
    midp_draw_line(g, x + w, y + ry, x + w, y + h - ry);
    midp_draw_arc(g, x, y, rx * 2, ry * 2, 90, 90);
    midp_draw_arc(g, x + w - rx * 2, y, rx * 2, ry * 2, 0, 90);
    midp_draw_arc(g, x, y + h - ry * 2, rx * 2, ry * 2, 180, 90);
    midp_draw_arc(g, x + w - rx * 2, y + h - ry * 2, rx * 2, ry * 2, 270, 90);
}

void midp_fill_round_rect(const MidpGraphics *g, int32_t x, int32_t y,
                          int32_t w, int32_t h, int32_t arc_w, int32_t arc_h) {
    if (w <= 0 || h <= 0) return;
    int32_t rx = arc_w >> 1;
    int32_t ry = arc_h >> 1;
    if (rx <= 0 || ry <= 0) { midp_fill_rect(g, x, y, w, h); return; }
    if (rx * 2 > w) rx = w >> 1;
    if (ry * 2 > h) ry = h >> 1;
    midp_fill_rect(g, x + rx, y, w - 2 * rx, h);
    midp_fill_rect(g, x, y + ry, rx, h - 2 * ry);
    midp_fill_rect(g, x + w - rx, y + ry, rx, h - 2 * ry);
    midp_fill_arc(g, x, y, rx * 2, ry * 2, 90, 90);
    midp_fill_arc(g, x + w - rx * 2, y, rx * 2, ry * 2, 0, 90);
    midp_fill_arc(g, x, y + h - ry * 2, rx * 2, ry * 2, 180, 90);
    midp_fill_arc(g, x + w - rx * 2, y + h - ry * 2, rx * 2, ry * 2, 270, 90);
}

/* Chebyshev 5th-order fixed-point sin (Q16.16) in registers, angle -32768..32767 = -PI..+PI */
static midp_fixed16_t fast_sin_q16(int32_t deg) {
    int32_t d = deg % 360;
    if (d < 0) d += 360;
    if (d > 180) d -= 360;
    int32_t angle = (d * 32768) / 180;
    if (angle > 16384) angle = 32768 - angle;
    else if (angle < -16384) angle = -32768 - angle;
    int32_t x2 = (angle * angle) >> 15;
    int32_t res = 13490;
    res = 204522 - ((x2 * res) >> 15);
    res = (x2 * res) >> 15;
    res = 205887 - res;
    return (angle * res) >> 13;
}

static midp_fixed16_t fast_cos_q16(int32_t deg) {
    return fast_sin_q16(deg + 90);
}

void midp_draw_arc(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h,
                   int32_t start_angle, int32_t arc_angle) {
    if (w <= 0 || h <= 0 || arc_angle == 0) return;
    if (arc_angle > 360) arc_angle = 360;
    if (arc_angle < -360) arc_angle = -360;
    int32_t cx = x + (w >> 1);
    int32_t cy = y + (h >> 1);
    int32_t rx = w >> 1;
    int32_t ry = h >> 1;
    int32_t steps = (rx + ry) > 24 ? 36 : 20;
    int32_t px0 = cx + MIDP_FIX16_TO_INT(rx * fast_cos_q16(start_angle));
    int32_t py0 = cy - MIDP_FIX16_TO_INT(ry * fast_sin_q16(start_angle));
    for (int32_t i = 1; i <= steps; i++) {
        int32_t a = start_angle + (arc_angle * i) / steps;
        int32_t px1 = cx + MIDP_FIX16_TO_INT(rx * fast_cos_q16(a));
        int32_t py1 = cy - MIDP_FIX16_TO_INT(ry * fast_sin_q16(a));
        midp_draw_line(g, px0, py0, px1, py1);
        px0 = px1; py0 = py1;
    }
}

void midp_fill_arc(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h,
                   int32_t start_angle, int32_t arc_angle) {
    if (w <= 0 || h <= 0 || arc_angle == 0) return;
    if (arc_angle > 360) arc_angle = 360;
    if (arc_angle < -360) arc_angle = -360;
    int32_t cx = x + (w >> 1);
    int32_t cy = y + (h >> 1);
    int32_t rx = w >> 1;
    int32_t ry = h >> 1;
    int32_t steps = (rx + ry) > 24 ? 36 : 20;
    int32_t px0 = cx + MIDP_FIX16_TO_INT(rx * fast_cos_q16(start_angle));
    int32_t py0 = cy - MIDP_FIX16_TO_INT(ry * fast_sin_q16(start_angle));
    for (int32_t i = 1; i <= steps; i++) {
        int32_t a = start_angle + (arc_angle * i) / steps;
        int32_t px1 = cx + MIDP_FIX16_TO_INT(rx * fast_cos_q16(a));
        int32_t py1 = cy - MIDP_FIX16_TO_INT(ry * fast_sin_q16(a));
        midp_fill_triangle(g, cx, cy, px0, py0, px1, py1);
        px0 = px1; py0 = py1;
    }
}

static inline uint16_t blend_rgb565_a8(uint16_t fg, uint16_t bg, uint8_t a) {
    if (a >= 252u) return fg;
    if (a <= 3u) return bg;
    uint32_t inv = 255u - a;
    uint32_t r = (((fg >> 11) & 0x1Fu) * a + ((bg >> 11) & 0x1Fu) * inv + 128u) >> 8;
    uint32_t g = (((fg >> 5) & 0x3Fu) * a + ((bg >> 5) & 0x3Fu) * inv + 128u) >> 8;
    uint32_t b = ((fg & 0x1Fu) * a + (bg & 0x1Fu) * inv + 128u) >> 8;
    if (r > 31u) r = 31u;
    if (g > 63u) g = 63u;
    if (b > 31u) b = 31u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void apply_anchor_box(int32_t anchor, int32_t w, int32_t h,
                             int32_t *io_x, int32_t *io_y) {
    if (anchor & MIDP_HCENTER) *io_x -= w >> 1;
    else if (anchor & MIDP_RIGHT) *io_x -= w;
    if (anchor & MIDP_VCENTER) *io_y -= h >> 1;
    else if (anchor & MIDP_BOTTOM) *io_y -= h;
}

void midp_draw_region(const MidpGraphics *g, int32_t img_handle,
                      int32_t x_src, int32_t y_src, int32_t w, int32_t h,
                      int32_t transform, int32_t x_dst, int32_t y_dst, int32_t anchor) {
    MidpImage *dst = midp_image_slot_mut(g ? g->image_handle : -1);
    const MidpImage *src = midp_image_get(img_handle);
    if (!dst || !dst->is_mutable || !src || w <= 0 || h <= 0) return;

    if (x_src < 0 || y_src < 0 || x_src + w > src->width || y_src + h > src->height) return;

    int32_t out_w = (transform >= 4) ? h : w;
    int32_t out_h = (transform >= 4) ? w : h;

    int32_t dx0 = x_dst + g->tx;
    int32_t dy0 = y_dst + g->ty;
    apply_anchor_box(anchor, out_w, out_h, &dx0, &dy0);

    int32_t cx0, cy0, cx1, cy1;
    effective_clip(g, dst, &cx0, &cy0, &cx1, &cy1);

    int32_t rx0 = (dx0 > cx0) ? dx0 : cx0;
    int32_t ry0 = (dy0 > cy0) ? dy0 : cy0;
    int32_t rx1 = (dx0 + out_w < cx1) ? (dx0 + out_w) : cx1;
    int32_t ry1 = (dy0 + out_h < cy1) ? (dy0 + out_h) : cy1;
    if (rx0 >= rx1 || ry0 >= ry1) return;

    /* Fast path: TRANS_NONE */
    if (transform == MIDP_TRANS_NONE) {
        int32_t span = rx1 - rx0;
        int32_t sx_start = x_src + (rx0 - dx0);
        for (int32_t py = ry0; py < ry1; py++) {
            int32_t sy = y_src + (py - dy0);
            const uint16_t *sp = src->rgb565 + (size_t)sy * (size_t)src->width + (size_t)sx_start;
            uint16_t *dp = dst->rgb565 + (size_t)py * (size_t)dst->width + (size_t)rx0;
            if (src->alpha_mode == MIDP_ALPHA_OPAQUE || !src->alpha) {
                memcpy(dp, sp, (size_t)span * sizeof(uint16_t));
            } else if (src->alpha_mode == MIDP_ALPHA_BITMASK_1BIT) {
                const uint8_t *sa = src->alpha + (size_t)sy * (size_t)src->width + (size_t)sx_start;
                for (int32_t i = 0; i < span; i++) {
                    if (sa[i]) dp[i] = sp[i];
                }
            } else {
                const uint8_t *sa = src->alpha + (size_t)sy * (size_t)src->width + (size_t)sx_start;
                for (int32_t i = 0; i < span; i++) {
                    dp[i] = blend_rgb565_a8(sp[i], dp[i], sa[i]);
                }
            }
        }
        return;
    }

    /* General transformed path */
    for (int32_t py = ry0; py < ry1; py++) {
        int32_t ly = py - dy0;
        uint16_t *dp = dst->rgb565 + (size_t)py * (size_t)dst->width;
        for (int32_t px = rx0; px < rx1; px++) {
            int32_t lx = px - dx0;
            int32_t sx = 0, sy = 0;
            switch (transform) {
                case MIDP_TRANS_MIRROR_ROT180: sx = lx;         sy = h - 1 - ly; break;
                case MIDP_TRANS_MIRROR:        sx = w - 1 - lx; sy = ly;         break;
                case MIDP_TRANS_ROT180:        sx = w - 1 - lx; sy = h - 1 - ly; break;
                case MIDP_TRANS_MIRROR_ROT270: sx = ly;         sy = lx;         break;
                case MIDP_TRANS_ROT90:         sx = ly;         sy = h - 1 - lx; break;
                case MIDP_TRANS_ROT270:        sx = w - 1 - ly; sy = lx;         break;
                case MIDP_TRANS_MIRROR_ROT90:  sx = w - 1 - ly; sy = h - 1 - lx; break;
                default:                       sx = lx;         sy = ly;         break;
            }
            size_t si = (size_t)(y_src + sy) * (size_t)src->width + (size_t)(x_src + sx);
            if (!src->alpha || src->alpha_mode == MIDP_ALPHA_OPAQUE) {
                dp[px] = src->rgb565[si];
            } else if (src->alpha_mode == MIDP_ALPHA_BITMASK_1BIT) {
                if (src->alpha[si]) dp[px] = src->rgb565[si];
            } else {
                dp[px] = blend_rgb565_a8(src->rgb565[si], dp[px], src->alpha[si]);
            }
        }
    }
}

void midp_draw_image(const MidpGraphics *g, int32_t img_handle,
                     int32_t x, int32_t y, int32_t anchor) {
    const MidpImage *src = midp_image_get(img_handle);
    if (!src) return;
    midp_draw_region(g, img_handle, 0, 0, src->width, src->height,
                     MIDP_TRANS_NONE, x, y, anchor);
}

void midp_draw_rgb(const MidpGraphics *g, const int32_t *rgb_data, int32_t offset,
                   int32_t scanlength, int32_t x, int32_t y,
                   int32_t w, int32_t h, bool process_alpha) {
    MidpImage *dst = midp_image_slot_mut(g ? g->image_handle : -1);
    if (!dst || !dst->is_mutable || !rgb_data || w <= 0 || h <= 0) return;

    int32_t dx0 = x + g->tx;
    int32_t dy0 = y + g->ty;
    int32_t cx0, cy0, cx1, cy1;
    effective_clip(g, dst, &cx0, &cy0, &cx1, &cy1);

    int32_t rx0 = (dx0 > cx0) ? dx0 : cx0;
    int32_t ry0 = (dy0 > cy0) ? dy0 : cy0;
    int32_t rx1 = (dx0 + w < cx1) ? (dx0 + w) : cx1;
    int32_t ry1 = (dy0 + h < cy1) ? (dy0 + h) : cy1;
    if (rx0 >= rx1 || ry0 >= ry1) return;

    bool prof = midp_profile_enabled();
    uint32_t t0 = prof ? midp_plat_ticks_ms() : 0u;

    if (!process_alpha) {
        for (int32_t py = ry0; py < ry1; py++) {
            int32_t srow = offset + (py - dy0) * scanlength + (rx0 - dx0);
            uint16_t *dp = dst->rgb565 + (size_t)py * (size_t)dst->width + (size_t)rx0;
            int32_t span = rx1 - rx0;
            for (int32_t i = 0; i < span; i++) {
                dp[i] = midp_argb_to_565((uint32_t)rgb_data[srow + i]);
            }
        }
    } else {
        for (int32_t py = ry0; py < ry1; py++) {
            int32_t srow = offset + (py - dy0) * scanlength + (rx0 - dx0);
            uint16_t *dp = dst->rgb565 + (size_t)py * (size_t)dst->width + (size_t)rx0;
            int32_t span = rx1 - rx0;
            for (int32_t i = 0; i < span; i++) {
                uint32_t argb = (uint32_t)rgb_data[srow + i];
                uint32_t a = (argb >> 24) & 0xFFu;
                if (a <= 3u) continue;
                uint16_t fg = midp_argb_to_565(argb);
                if (a >= 252u) dp[i] = fg;
                else dp[i] = blend_rgb565_a8(fg, dp[i], (uint8_t)a);
            }
        }
    }
    if (prof) {
        midp_profile_add_draw_rgb(midp_plat_ticks_ms() - t0);
    }
}

void midp_copy_area(const MidpGraphics *g, int32_t x_src, int32_t y_src,
                    int32_t w, int32_t h, int32_t x_dst, int32_t y_dst, int32_t anchor) {
    MidpImage *dst = midp_image_slot_mut(g ? g->image_handle : -1);
    if (!dst || !dst->is_mutable || w <= 0 || h <= 0) return;

    int32_t sx0 = x_src + g->tx;
    int32_t sy0 = y_src + g->ty;
    int32_t dx0 = x_dst + g->tx;
    int32_t dy0 = y_dst + g->ty;
    apply_anchor_box(anchor, w, h, &dx0, &dy0);

    int32_t cx0, cy0, cx1, cy1;
    effective_clip(g, dst, &cx0, &cy0, &cx1, &cy1);

    int32_t rx0 = (dx0 > cx0) ? dx0 : cx0;
    int32_t ry0 = (dy0 > cy0) ? dy0 : cy0;
    int32_t rx1 = (dx0 + w < cx1) ? (dx0 + w) : cx1;
    int32_t ry1 = (dy0 + h < cy1) ? (dy0 + h) : cy1;
    if (rx0 >= rx1 || ry0 >= ry1) return;

    int32_t copy_w = rx1 - rx0;
    int32_t copy_h = ry1 - ry0;
    int32_t src_off_x = rx0 - dx0;
    int32_t src_off_y = ry0 - dy0;

    bool bottom_up = (dy0 > sy0);
    for (int32_t k = 0; k < copy_h; k++) {
        int32_t r = bottom_up ? (copy_h - 1 - k) : k;
        int32_t sy = sy0 + src_off_y + r;
        int32_t dy = ry0 + r;
        int32_t sx = sx0 + src_off_x;
        if (sy < 0 || sy >= dst->height || sx < 0 || sx + copy_w > dst->width) continue;
        memmove(dst->rgb565 + (size_t)dy * (size_t)dst->width + (size_t)rx0,
                dst->rgb565 + (size_t)sy * (size_t)dst->width + (size_t)sx,
                (size_t)copy_w * sizeof(uint16_t));
    }
}

extern void midp_hw_draw_text(uint16_t *hw_fb, int32_t hw_w, int32_t hw_h,
                              int32_t x, int32_t y, const char *ascii, uint16_t color);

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
    uint16_t *dst_fb = direct_fb ? locked_fb : g_hw_fb;

    bool overlay_open = midp_overlay_is_open();
    uint8_t dbg_hud = midp_core_debug_hud_enabled();
    bool has_borders = (g_dst_x0 > 0 || g_dst_y0 > 0 || g_dst_w < MIDP_HW_WIDTH || g_dst_h < MIDP_HW_HEIGHT);
    if ((g_prev_overlay_open && !overlay_open) || (g_prev_debug_hud && !dbg_hud)) {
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

    if (g_scale_mode == MIDP_SCALE_ROTATE90) {
        /* Rotate 90 deg CCW or CW so 240x320 vertical games fill 320x240 naturally:
           screen top -> left or right? Standard vertical handheld rotation:
           src (vx, vy) maps from hw (x, y) via vx = g_virt_w - 1 - sy, vy = sx */
        for (int32_t y = 0; y < g_dst_h; y++) {
            uint16_t sy = g_lut_y[y];
            int32_t vx = g_virt_w - 1 - (int32_t)sy;
            if (vx < 0) vx = 0;
            if (vx >= g_virt_w) vx = g_virt_w - 1;
            uint16_t *dst_row = dst_fb + (size_t)(g_dst_y0 + y) * MIDP_HW_WIDTH + (size_t)g_dst_x0;
            for (int32_t x = 0; x < g_dst_w; x++) {
                uint16_t vy = g_lut_x[x];
                dst_row[x] = scr->rgb565[(size_t)vy * (size_t)g_virt_w + (size_t)vx];
            }
        }
    } else if (g_dst_x0 == 0 && g_dst_y0 == 0 &&
               g_dst_w == MIDP_HW_WIDTH && g_dst_h == MIDP_HW_HEIGHT &&
               g_virt_w == MIDP_HW_WIDTH && g_virt_h == MIDP_HW_HEIGHT) {
        memcpy(dst_fb, scr->rgb565, (size_t)MIDP_HW_WIDTH * (size_t)MIDP_HW_HEIGHT * sizeof(uint16_t));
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

    draw_debug_hud(dst_fb);
    if (midp_overlay_is_open()) {
        midp_overlay_render(dst_fb, MIDP_HW_WIDTH, MIDP_HW_HEIGHT);
    }
    uint32_t tb0 = prof ? midp_plat_ticks_ms() : 0u;
    if (direct_fb) {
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
