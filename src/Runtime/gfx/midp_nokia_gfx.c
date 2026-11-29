#include "midp_gfx.h"
#include "midp_font_data.h"
#include "../core/midp_core.h"

#include <stdio.h>
#include <stdlib.h>

extern MidpImage *midp_image_slot_mut(int32_t handle);
extern void midp_gfx_put_pixel_clipped(const MidpGraphics *g, int32_t x, int32_t y, uint16_t color);

/* Nokia DirectGraphics format constants */
enum {
    NOKIA_TYPE_BYTE_1_GRAY     = 1,
    NOKIA_TYPE_USHORT_4444_ARGB = 4444,
    NOKIA_TYPE_USHORT_1555_ARGB = 1555,
    NOKIA_TYPE_USHORT_565_RGB   = 565,
    NOKIA_TYPE_INT_8888_ARGB    = 8888
};

/* Nokia DirectGraphics manipulation constants */
enum {
    NOKIA_FLIP_HORIZONTAL = 0x2000,
    NOKIA_FLIP_VERTICAL   = 0x4000,
    NOKIA_ROTATE_90       = 90,
    NOKIA_ROTATE_180      = 180,
    NOKIA_ROTATE_270      = 270
};

static inline uint16_t blend_a8_hw(uint16_t fg, uint16_t bg, uint8_t a) {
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

/* Direct hw_fb 6x8 text drawer for debug HUD and Select overlay */
void midp_hw_draw_text(uint16_t *hw_fb, int32_t hw_w, int32_t hw_h,
                       int32_t x, int32_t y, const char *ascii, uint16_t color) {
    if (!hw_fb || !ascii) return;
    int32_t cx = x;
    for (const char *p = ascii; *p; p++) {
        uint8_t ch = (uint8_t)*p;
        uint32_t idx = (ch >= 0x20u && ch <= 0x7Eu) ? (uint32_t)(ch - 0x20u) : 0u;
        const uint8_t *rows = midp_font_small_6x8[idx];
        for (int32_t ry = 0; ry < 8; ry++) {
            int32_t py = y + ry;
            if (py < 0 || py >= hw_h) continue;
            uint8_t bits = rows[ry];
            for (int32_t rx = 0; rx < 6; rx++) {
                int32_t px = cx + rx;
                if (px >= 0 && px < hw_w && (bits & (uint8_t)(0x80u >> rx))) {
                    hw_fb[(size_t)py * (size_t)hw_w + (size_t)px] = color;
                }
            }
        }
        cx += 6;
    }
}

void midp_hw_fill_rect(uint16_t *hw_fb, int32_t hw_w, int32_t hw_h,
                       int32_t x, int32_t y, int32_t w, int32_t h, uint16_t color) {
    if (!hw_fb || w <= 0 || h <= 0) return;
    int32_t x0 = x < 0 ? 0 : x;
    int32_t y0 = y < 0 ? 0 : y;
    int32_t x1 = (x + w > hw_w) ? hw_w : (x + w);
    int32_t y1 = (y + h > hw_h) ? hw_h : (y + h);
    for (int32_t py = y0; py < y1; py++) {
        uint16_t *row = hw_fb + (size_t)py * (size_t)hw_w;
        for (int32_t px = x0; px < x1; px++) row[px] = color;
    }
}

void midp_nokia_draw_pixels_u16(const MidpGraphics *g, const uint16_t *pixels,
                                bool transparency, int32_t offset, int32_t scanlength,
                                int32_t x, int32_t y, int32_t w, int32_t h,
                                int32_t manipulation, int32_t format) {
    MidpImage *dst = midp_image_slot_mut(g ? g->image_handle : -1);
    if (!dst || !dst->is_mutable || !pixels || w <= 0 || h <= 0) return;

    int32_t rot = manipulation & 0x0FFFu;
    bool flip_h = (manipulation & NOKIA_FLIP_HORIZONTAL) != 0;
    bool flip_v = (manipulation & NOKIA_FLIP_VERTICAL) != 0;
    int32_t out_w = (rot == NOKIA_ROTATE_90 || rot == NOKIA_ROTATE_270) ? h : w;
    int32_t out_h = (rot == NOKIA_ROTATE_90 || rot == NOKIA_ROTATE_270) ? w : h;

    int32_t cx0 = g->clip_x < 0 ? 0 : g->clip_x;
    int32_t cy0 = g->clip_y < 0 ? 0 : g->clip_y;
    int32_t cx1 = (g->clip_x + g->clip_w > dst->width) ? dst->width : (g->clip_x + g->clip_w);
    int32_t cy1 = (g->clip_y + g->clip_h > dst->height) ? dst->height : (g->clip_y + g->clip_h);

    int32_t dx0 = x + g->tx;
    int32_t dy0 = y + g->ty;
    for (int32_t ly = 0; ly < out_h; ly++) {
        int32_t py = dy0 + ly;
        if (py < cy0 || py >= cy1) continue;
        for (int32_t lx = 0; lx < out_w; lx++) {
            int32_t px = dx0 + lx;
            if (px < cx0 || px >= cx1) continue;

            int32_t sx = lx, sy = ly;
            if (rot == NOKIA_ROTATE_90)       { sx = ly;         sy = h - 1 - lx; }
            else if (rot == NOKIA_ROTATE_180) { sx = w - 1 - lx; sy = h - 1 - ly; }
            else if (rot == NOKIA_ROTATE_270) { sx = w - 1 - ly; sy = lx; }
            if (flip_h) sx = w - 1 - sx;
            if (flip_v) sy = h - 1 - sy;

            uint16_t raw = pixels[offset + sy * scanlength + sx];
            uint16_t fg = 0;
            uint8_t a = 255u;
            if (format == NOKIA_TYPE_USHORT_4444_ARGB) {
                uint8_t r = (uint8_t)(((raw >> 8) & 0x0Fu) * 17u);
                uint8_t gr = (uint8_t)(((raw >> 4) & 0x0Fu) * 17u);
                uint8_t b = (uint8_t)((raw & 0x0Fu) * 17u);
                a = transparency ? (uint8_t)(((raw >> 12) & 0x0Fu) * 17u) : 255u;
                fg = midp_rgb888_to_565(r, gr, b);
            } else if (format == NOKIA_TYPE_USHORT_1555_ARGB) {
                uint8_t r = (uint8_t)(((raw >> 10) & 0x1Fu) * 255u / 31u);
                uint8_t gr = (uint8_t)(((raw >> 5) & 0x1Fu) * 255u / 31u);
                uint8_t b = (uint8_t)((raw & 0x1Fu) * 255u / 31u);
                a = (!transparency || (raw & 0x8000u)) ? 255u : 0u;
                fg = midp_rgb888_to_565(r, gr, b);
            } else {
                fg = raw;
                a = 255u;
            }

            size_t di = (size_t)py * (size_t)dst->width + (size_t)px;
            if (a == 255u) dst->rgb565[di] = fg;
            else if (a > 0u) dst->rgb565[di] = blend_a8_hw(fg, dst->rgb565[di], a);
        }
    }
}

void midp_nokia_draw_polygon(const MidpGraphics *g, const int32_t *x_pts, int32_t x_off,
                             const int32_t *y_pts, int32_t y_off, int32_t n_pts,
                             uint32_t argb_color) {
    if (!g || !x_pts || !y_pts || n_pts < 2) return;
    MidpGraphics tmp = *g;
    tmp.argb = argb_color;
    tmp.rgb565 = midp_argb_to_565(argb_color);
    for (int32_t i = 0; i < n_pts; i++) {
        int32_t j = (i + 1) % n_pts;
        midp_draw_line(&tmp, x_pts[x_off + i], y_pts[y_off + i],
                       x_pts[x_off + j], y_pts[y_off + j]);
    }
}

void midp_nokia_fill_polygon(const MidpGraphics *g, const int32_t *x_pts, int32_t x_off,
                             const int32_t *y_pts, int32_t y_off, int32_t n_pts,
                             uint32_t argb_color) {
    MidpImage *dst = midp_image_slot_mut(g ? g->image_handle : -1);
    if (!dst || !dst->is_mutable || !x_pts || !y_pts || n_pts < 3) return;

    int32_t miny = y_pts[y_off], maxy = y_pts[y_off];
    for (int32_t i = 1; i < n_pts; i++) {
        int32_t vy = y_pts[y_off + i];
        if (vy < miny) miny = vy;
        if (vy > maxy) maxy = vy;
    }

    int32_t cy0 = g->clip_y < 0 ? 0 : g->clip_y;
    int32_t cy1 = (g->clip_y + g->clip_h > dst->height) ? dst->height : (g->clip_y + g->clip_h);
    int32_t cx0 = g->clip_x < 0 ? 0 : g->clip_x;
    int32_t cx1 = (g->clip_x + g->clip_w > dst->width) ? dst->width : (g->clip_x + g->clip_w);

    int32_t nodes[128];
    uint16_t fg = midp_argb_to_565(argb_color);
    uint8_t a = (uint8_t)((argb_color >> 24) & 0xFFu);
    if (a == 0u) return;

    for (int32_t y = miny; y <= maxy; y++) {
        int32_t py = y + g->ty;
        if (py < cy0 || py >= cy1) continue;
        int32_t n = 0;
        int32_t j = n_pts - 1;
        for (int32_t i = 0; i < n_pts && n < 128; i++) {
            int32_t yi = y_pts[y_off + i], yj = y_pts[y_off + j];
            int32_t xi = x_pts[x_off + i], xj = x_pts[x_off + j];
            if ((yi < y && yj >= y) || (yj < y && yi >= y)) {
                nodes[n++] = xi + ((y - yi) * (xj - xi)) / (yj - yi);
            }
            j = i;
        }
        for (int32_t i = 0; i < n - 1; i++) {
            for (int32_t k = i + 1; k < n; k++) {
                if (nodes[k] < nodes[i]) {
                    int32_t tmp = nodes[i]; nodes[i] = nodes[k]; nodes[k] = tmp;
                }
            }
        }
        for (int32_t i = 0; i + 1 < n; i += 2) {
            int32_t x0 = nodes[i] + g->tx;
            int32_t x1 = nodes[i + 1] + g->tx;
            if (x0 < cx0) x0 = cx0;
            if (x1 >= cx1) x1 = cx1 - 1;
            uint16_t *row = dst->rgb565 + (size_t)py * (size_t)dst->width;
            if (a >= 252u) {
                for (int32_t px = x0; px <= x1; px++) row[px] = fg;
            } else {
                for (int32_t px = x0; px <= x1; px++) row[px] = blend_a8_hw(fg, row[px], a);
            }
        }
    }
    (void)midp_gfx_put_pixel_clipped;
}
