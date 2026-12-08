#include "midp_gfx.h"
#include "../core/midp_core.h"
#include "../platform/midp_platform.h"

#include <string.h>

extern MidpImage *midp_image_slot_mut(int32_t handle);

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
    g->clip_w = dst ? dst->width : midp_gfx_virtual_width();
    g->clip_h = dst ? dst->height : midp_gfx_virtual_height();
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

    int32_t span = x1 - x0;
    for (int32_t row = y0; row < y1; row++) {
        midp_fill_span_565(dst->rgb565 + (size_t)row * (size_t)dst->width + (size_t)x0, span, g->rgb565);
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
    midp_fill_span_565(dst->rgb565 + (size_t)y * (size_t)dst->width + (size_t)x0, x1 - x0 + 1, col);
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

static void draw_arc_impl(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h,
                          int32_t start_angle, int32_t arc_angle, bool filled) {
    if (w <= 0 || h <= 0 || arc_angle == 0) return;
    if (arc_angle > 360) arc_angle = 360;
    if (arc_angle < -360) arc_angle = -360;
    int32_t rx = w >> 1;
    int32_t ry = h >> 1;
    int32_t cx = x + rx;
    int32_t cy = y + ry;
    int32_t steps = (rx + ry) > 24 ? 36 : 20;
    int32_t px0 = cx + MIDP_FIX16_TO_INT(rx * fast_cos_q16(start_angle));
    int32_t py0 = cy - MIDP_FIX16_TO_INT(ry * fast_sin_q16(start_angle));
    for (int32_t i = 1; i <= steps; i++) {
        int32_t a = start_angle + (arc_angle * i) / steps;
        int32_t px1 = cx + MIDP_FIX16_TO_INT(rx * fast_cos_q16(a));
        int32_t py1 = cy - MIDP_FIX16_TO_INT(ry * fast_sin_q16(a));
        if (filled) midp_fill_triangle(g, cx, cy, px0, py0, px1, py1);
        else midp_draw_line(g, px0, py0, px1, py1);
        px0 = px1; py0 = py1;
    }
}

void midp_draw_arc(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h,
                   int32_t start_angle, int32_t arc_angle) {
    draw_arc_impl(g, x, y, w, h, start_angle, arc_angle, false);
}

void midp_fill_arc(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h,
                   int32_t start_angle, int32_t arc_angle) {
    draw_arc_impl(g, x, y, w, h, start_angle, arc_angle, true);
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
                    dp[i] = midp_blend_rgb565_a8(sp[i], dp[i], sa[i]);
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
                dp[px] = midp_blend_rgb565_a8(src->rgb565[si], dp[px], src->alpha[si]);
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
                else dp[i] = midp_blend_rgb565_a8(fg, dp[i], (uint8_t)a);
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
