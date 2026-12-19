#include "midp_gfx.h"
#include "midp_font_data.h"
#include <stddef.h>

/* Internal pixel plotter implemented in midp_gfx.c */
extern void midp_gfx_put_pixel_clipped(const MidpGraphics *g, int32_t x, int32_t y, uint16_t color);

static void font_metrics(MidpFontSize size, int32_t *out_w, int32_t *out_h,
                         int32_t *out_base) {
    switch (size) {
        case MIDP_FONT_SMALL:
            *out_w = 6; *out_h = 8; *out_base = 7;
            break;
        case MIDP_FONT_LARGE:
            *out_w = 8; *out_h = 16; *out_base = 13;
            break;
        case MIDP_FONT_MEDIUM:
        default:
            *out_w = 8; *out_h = 12; *out_base = 10;
            break;
    }
}

static uint32_t next_utf8_cp(const uint8_t *s, int32_t len, int32_t *io_pos) {
    int32_t i = *io_pos;
    if (i >= len) return 0;
    uint8_t c0 = s[i++];
    if (c0 < 0x80u) {
        *io_pos = i;
        return c0;
    }
    if ((c0 & 0xE0u) == 0xC0u && i < len) {
        uint8_t c1 = s[i++];
        *io_pos = i;
        return ((uint32_t)(c0 & 0x1Fu) << 6) | (uint32_t)(c1 & 0x3Fu);
    }
    if ((c0 & 0xF0u) == 0xE0u && i + 1 < len) {
        uint8_t c1 = s[i++];
        uint8_t c2 = s[i++];
        *io_pos = i;
        return ((uint32_t)(c0 & 0x0Fu) << 12) |
               ((uint32_t)(c1 & 0x3Fu) << 6) |
               (uint32_t)(c2 & 0x3Fu);
    }
    if ((c0 & 0xF8u) == 0xF0u && i + 2 < len) {
        uint8_t c1 = s[i++];
        uint8_t c2 = s[i++];
        uint8_t c3 = s[i++];
        *io_pos = i;
        return ((uint32_t)(c0 & 0x07u) << 18) |
               ((uint32_t)(c1 & 0x3Fu) << 12) |
               ((uint32_t)(c2 & 0x3Fu) << 6) |
               (uint32_t)(c3 & 0x3Fu);
    }
    *io_pos = i;
    return '?';
}

static uint32_t glyph_index_for_cp(uint32_t cp) {
    if (cp >= MIDP_FONT_ASCII_START && cp <= MIDP_FONT_ASCII_END) {
        return cp - MIDP_FONT_ASCII_START;
    }
    if (cp >= MIDP_FONT_CYR_START && cp <= MIDP_FONT_CYR_END) {
        return (MIDP_FONT_ASCII_END - MIDP_FONT_ASCII_START + 1u) +
               (cp - MIDP_FONT_CYR_START);
    }
    if (cp == 0x00A0u) {
        return 0u; /* NBSP -> space */
    }
    return (uint32_t)('?' - MIDP_FONT_ASCII_START);
}

static const uint8_t *glyph_rows(MidpFontSize size, uint32_t cp) {
    uint32_t idx = glyph_index_for_cp(cp);
    if (idx >= MIDP_FONT_GLYPH_COUNT) idx = 0;
    switch (size) {
        case MIDP_FONT_SMALL:  return midp_font_small_6x8[idx];
        case MIDP_FONT_LARGE:  return midp_font_large_8x16[idx];
        case MIDP_FONT_MEDIUM:
        default:               return midp_font_medium_8x12[idx];
    }
}

int32_t midp_font_height(MidpFontSize size) {
    int32_t w, h, b;
    font_metrics(size, &w, &h, &b);
    return h;
}

int32_t midp_font_baseline(MidpFontSize size) {
    int32_t w, h, b;
    font_metrics(size, &w, &h, &b);
    return b;
}

int32_t midp_font_utf8_width(MidpFontSize size, const char *utf8, int32_t len) {
    if (!utf8 || len <= 0) return 0;
    int32_t cw, ch, cb;
    font_metrics(size, &cw, &ch, &cb);
    int32_t pos = 0;
    int32_t count = 0;
    while (pos < len && utf8[pos] != '\0') {
        uint32_t cp = next_utf8_cp((const uint8_t *)utf8, len, &pos);
        if (cp < 0x20u) continue;
        count++;
    }
    return count * cw;
}

void midp_draw_utf8(const MidpGraphics *g, const char *utf8, int32_t len,
                    int32_t x, int32_t y, int32_t anchor) {
    if (!g || !utf8 || len <= 0) return;

    int32_t cw, ch, cbase;
    font_metrics((MidpFontSize)g->font_size, &cw, &ch, &cbase);
    int32_t text_w = midp_font_utf8_width((MidpFontSize)g->font_size, utf8, len);

    int32_t dx = x + g->tx;
    int32_t dy = y + g->ty;

    if (anchor & MIDP_HCENTER) {
        dx -= text_w >> 1;
    } else if (anchor & MIDP_RIGHT) {
        dx -= text_w;
    }

    if (anchor & MIDP_BOTTOM) {
        dy -= ch;
    } else if (anchor & MIDP_BASELINE) {
        dy -= cbase;
    } else if (anchor & MIDP_VCENTER) {
        dy -= ch >> 1;
    }

    int32_t pos = 0;
    int32_t cx = dx;
    while (pos < len && utf8[pos] != '\0') {
        uint32_t cp = next_utf8_cp((const uint8_t *)utf8, len, &pos);
        if (cp < 0x20u) continue;
        const uint8_t *rows = glyph_rows((MidpFontSize)g->font_size, cp);
        for (int32_t ry = 0; ry < ch; ry++) {
            uint8_t bits = rows[ry];
            if (bits == 0) continue;
            int32_t py = dy + ry;
            for (int32_t rx = 0; rx < cw; rx++) {
                if (bits & (uint8_t)(0x80u >> rx)) {
                    midp_gfx_put_pixel_clipped(g, cx + rx, py, g->rgb565);
                }
            }
        }
        cx += cw;
    }
}
