#ifndef MIDP_GFX_H
#define MIDP_GFX_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MIDP_HW_WIDTH  320
#define MIDP_HW_HEIGHT 240

/* J2ME javax.microedition.lcdui.Graphics anchors */
enum {
    MIDP_HCENTER  = 1,
    MIDP_VCENTER  = 2,
    MIDP_LEFT     = 4,
    MIDP_RIGHT    = 8,
    MIDP_TOP      = 16,
    MIDP_BOTTOM   = 32,
    MIDP_BASELINE = 64
};

/* J2ME Graphics stroke styles */
enum {
    MIDP_SOLID  = 0,
    MIDP_DOTTED = 1
};

/* J2ME Sprite / Graphics.drawRegion transforms (exact MIDP 2.0 values) */
enum {
    MIDP_TRANS_NONE          = 0,
    MIDP_TRANS_MIRROR_ROT180 = 1,
    MIDP_TRANS_MIRROR        = 2,
    MIDP_TRANS_ROT180        = 3,
    MIDP_TRANS_MIRROR_ROT270 = 4,
    MIDP_TRANS_ROT90         = 5,
    MIDP_TRANS_ROT270        = 6,
    MIDP_TRANS_MIRROR_ROT90  = 7
};

typedef enum MidpAlphaMode {
    MIDP_ALPHA_OPAQUE       = 0,
    MIDP_ALPHA_BITMASK_1BIT = 1,
    MIDP_ALPHA_8BIT         = 2
} MidpAlphaMode;

typedef enum MidpScaleMode {
    MIDP_SCALE_FIT      = 0,
    MIDP_SCALE_CENTER   = 1,
    MIDP_SCALE_ROTATE90 = 2,
    MIDP_SCALE_STRETCH  = 3
} MidpScaleMode;

typedef enum MidpFontSize {
    MIDP_FONT_SMALL  = 0, /* 6x8  */
    MIDP_FONT_MEDIUM = 1, /* 8x12 */
    MIDP_FONT_LARGE  = 2  /* 8x16 */
} MidpFontSize;

/* Lazy texture mipmap & 1-bit colorkey cache attached to immutable PoT textures */
typedef struct MidpTexMip {
    uint16_t *rgb565[3]; /* mip levels 1..3 (half, quarter, eighth) */
    uint8_t *alpha[3];   /* corresponding alpha planes for 8-bit alpha textures */
    int32_t w[3];
    int32_t h[3];
    uint8_t max_level;   /* 0..3 */
    uint8_t has_colorkey; /* 1 when alpha_mode == BITMASK_1BIT was encoded as 0xF81F */
} MidpTexMip;

/* Native off-heap image surface (keeps pixel data outside TeaVM GC heap) */
typedef struct MidpImage {
    int32_t width;
    int32_t height;
    uint16_t *rgb565;
    uint8_t *alpha;
    MidpTexMip *tex_mip;
    uint8_t alpha_mode; /* MidpAlphaMode */
    uint8_t is_mutable;
    uint8_t in_use;
    uint8_t gc_mark;
} MidpImage;

typedef struct MidpGraphics {
    int32_t image_handle; /* 0 = virtual backbuffer, >0 = mutable MidpImage */
    int32_t tx;
    int32_t ty;
    int32_t clip_x;
    int32_t clip_y;
    int32_t clip_w;
    int32_t clip_h;
    uint32_t argb;
    uint16_t rgb565;
    uint8_t stroke_style;
    uint8_t font_size;
} MidpGraphics;

static inline uint16_t midp_rgb888_to_565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((uint16_t)(r & 0xF8) << 8) |
                      ((uint16_t)(g & 0xFC) << 3) |
                      ((uint16_t)(b >> 3)));
}

static inline uint16_t midp_argb_to_565(uint32_t argb) {
    return midp_rgb888_to_565(
        (uint8_t)((argb >> 16) & 0xFF),
        (uint8_t)((argb >> 8) & 0xFF),
        (uint8_t)(argb & 0xFF)
    );
}

static inline uint16_t midp_blend_rgb565_a8(uint16_t fg, uint16_t bg, uint8_t a) {
    uint32_t a5 = ((uint32_t)a + 4u) >> 3;
    if (a5 == 0u) return bg;
    if (a5 >= 32u) return fg;
    uint32_t inv5 = 32u - a5;
    uint32_t f_grb = ((uint32_t)fg | ((uint32_t)fg << 16)) & 0x07E0F81Fu;
    uint32_t b_grb = ((uint32_t)bg | ((uint32_t)bg << 16)) & 0x07E0F81Fu;
    uint32_t res = ((f_grb * a5 + b_grb * inv5) >> 5) & 0x07E0F81Fu;
    return (uint16_t)(res | (res >> 16));
}

static inline void midp_fill_span_565(uint16_t *dst, int32_t count, uint16_t c565) {
    if (count <= 0) return;
    if ((uintptr_t)dst & 2u) {
        *dst++ = c565;
        count--;
    }
    uint32_t c32 = (uint32_t)c565 | ((uint32_t)c565 << 16);
    uint32_t *p32 = (uint32_t *)dst;
    while (count >= 2) {
        *p32++ = c32;
        count -= 2;
    }
    if (count > 0) {
        *(uint16_t *)p32 = c565;
    }
}

bool midp_gfx_init(int32_t virtual_w, int32_t virtual_h, MidpScaleMode scale_mode);
void midp_gfx_shutdown(void);

void midp_gfx_set_scale_mode(MidpScaleMode mode);
MidpScaleMode midp_gfx_get_scale_mode(void);
int32_t midp_gfx_virtual_width(void);
int32_t midp_gfx_virtual_height(void);

/* Native Image Pool (handle > 0; handle 0 reserved for virtual screen) */
int32_t midp_image_create_mutable(int32_t w, int32_t h, uint16_t fill_rgb565);
int32_t midp_image_create_from_encoded(const uint8_t *data, int32_t len);
int32_t midp_image_create_from_rgb(const int32_t *argb, int32_t w, int32_t h, bool process_alpha);
int32_t midp_image_create_region(int32_t src_handle, int32_t x, int32_t y,
                                 int32_t w, int32_t h, int32_t transform);
void midp_image_release(int32_t handle);
void midp_image_gc_begin(void);
void midp_image_gc_mark(int32_t handle);
void midp_image_gc_sweep(void);
bool midp_image_should_gc(void);
const MidpImage *midp_image_get(int32_t handle);
void midp_image_get_rgb(int32_t handle, int32_t *dst_argb, int32_t offset,
                        int32_t scanlength, int32_t x, int32_t y, int32_t w, int32_t h);
bool midp_image_set_m3g_bytes(int32_t handle, int32_t x, int32_t y, int32_t w, int32_t h,
                              int32_t m3g_format, const uint8_t *bytes, int32_t bytes_len);

/* Graphics state & drawing */
void midp_graphics_reset(MidpGraphics *g, int32_t image_handle);
void midp_graphics_set_color(MidpGraphics *g, uint32_t rgb);
void midp_graphics_set_clip(MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h);
void midp_graphics_clip_rect(MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h);
void midp_graphics_translate(MidpGraphics *g, int32_t dx, int32_t dy);

void midp_draw_line(const MidpGraphics *g, int32_t x1, int32_t y1, int32_t x2, int32_t y2);
void midp_draw_rect(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h);
void midp_fill_rect(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h);
void midp_fill_triangle(const MidpGraphics *g, int32_t x1, int32_t y1,
                        int32_t x2, int32_t y2, int32_t x3, int32_t y3);
void midp_draw_round_rect(const MidpGraphics *g, int32_t x, int32_t y,
                          int32_t w, int32_t h, int32_t arc_w, int32_t arc_h);
void midp_fill_round_rect(const MidpGraphics *g, int32_t x, int32_t y,
                          int32_t w, int32_t h, int32_t arc_w, int32_t arc_h);
void midp_draw_arc(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h,
                   int32_t start_angle, int32_t arc_angle);
void midp_fill_arc(const MidpGraphics *g, int32_t x, int32_t y, int32_t w, int32_t h,
                   int32_t start_angle, int32_t arc_angle);

void midp_draw_image(const MidpGraphics *g, int32_t img_handle,
                     int32_t x, int32_t y, int32_t anchor);
void midp_draw_region(const MidpGraphics *g, int32_t img_handle,
                      int32_t x_src, int32_t y_src, int32_t w, int32_t h,
                      int32_t transform, int32_t x_dst, int32_t y_dst, int32_t anchor);
void midp_draw_rgb(const MidpGraphics *g, const int32_t *rgb_data, int32_t offset,
                   int32_t scanlength, int32_t x, int32_t y,
                   int32_t w, int32_t h, bool process_alpha);
void midp_copy_area(const MidpGraphics *g, int32_t x_src, int32_t y_src,
                    int32_t w, int32_t h, int32_t x_dst, int32_t y_dst, int32_t anchor);

/* Built-in ASCII + Cyrillic (U+0400..U+04FF) bitmap font */
int32_t midp_font_height(MidpFontSize size);
int32_t midp_font_baseline(MidpFontSize size);
int32_t midp_font_utf8_width(MidpFontSize size, const char *utf8, int32_t len);
void midp_draw_utf8(const MidpGraphics *g, const char *utf8, int32_t len,
                    int32_t x, int32_t y, int32_t anchor);

/* Scales virtual screen -> 320x240 RGB565 hardware buffer, draws overlay/HUD, presents */
void midp_gfx_present(void);
uint16_t *midp_gfx_hw_framebuffer(void);
bool midp_gfx_dump_bmp(const char *path);

/* Zlib inflate helper backed by stb_image (used by JSR-184 binary .m3g Loader) */
int32_t midp_zlib_inflate(const uint8_t *src, int32_t src_len, uint8_t *dst, int32_t dst_cap);

#ifdef __cplusplus
}
#endif

#endif /* MIDP_GFX_H */
