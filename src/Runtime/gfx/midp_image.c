#include "midp_gfx.h"
#include "../core/midp_core.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include "../third_party/stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <stdlib.h>
#include <string.h>

#define MIDP_MAX_IMAGES 8192

static MidpImage g_images[MIDP_MAX_IMAGES];
static uint32_t g_pool_bytes = 0;
static uint32_t g_pool_count = 0;
static int32_t g_alloc_cursor = 1;
static uint32_t g_gc_next_bytes = 2u * 1024u * 1024u;
static uint32_t g_gc_next_count = 512u;
static uint32_t g_gc_last_ms = 0u;

/* Virtual screen surface lives in slot 0 */
MidpImage *midp_image_slot_mut(int32_t handle) {
    if (handle < 0 || handle >= MIDP_MAX_IMAGES) return NULL;
    if (!g_images[handle].in_use) return NULL;
    return &g_images[handle];
}

const MidpImage *midp_image_get(int32_t handle) {
    return midp_image_slot_mut(handle);
}

void midp_image_get_pool_stats(uint32_t *out_bytes, uint32_t *out_count) {
    if (out_bytes) *out_bytes = g_pool_bytes;
    if (out_count) *out_count = g_pool_count;
}

int32_t midp_zlib_inflate(const uint8_t *src, int32_t src_len, uint8_t *dst, int32_t dst_cap) {
    if (!src || src_len <= 0 || !dst || dst_cap <= 0) return -1;
    return (int32_t)stbi_zlib_decode_buffer((char *)dst, (int)dst_cap, (const char *)src, (int)src_len);
}

static uint32_t calc_img_bytes(const MidpImage *img) {
    uint32_t px = (uint32_t)img->width * (uint32_t)img->height;
    uint32_t b = px * 2u;
    if (img->alpha) b += px;
    return b;
}

static int32_t alloc_handle(void) {
    int32_t start = g_alloc_cursor;
    if (start < 1 || start >= MIDP_MAX_IMAGES) start = 1;
    for (int32_t n = 0; n < MIDP_MAX_IMAGES - 1; n++) {
        int32_t i = start + n;
        if (i >= MIDP_MAX_IMAGES) i -= (MIDP_MAX_IMAGES - 1);
        if (!g_images[i].in_use) {
            g_alloc_cursor = (i + 1 < MIDP_MAX_IMAGES) ? (i + 1) : 1;
            return i;
        }
    }
    MIDP_LOG_ONCE("GFX", "Native MidpImage pool exhausted (8192 handles)");
    return -1;
}

bool midp_image_init_screen(int32_t w, int32_t h) {
    midp_image_release(0);
    MidpImage *scr = &g_images[0];
    memset(scr, 0, sizeof(*scr));
    scr->width = w;
    scr->height = h;
    scr->rgb565 = (uint16_t *)calloc((size_t)w * (size_t)h, sizeof(uint16_t));
    if (!scr->rgb565) return false;
    scr->alpha = NULL;
    scr->alpha_mode = MIDP_ALPHA_OPAQUE;
    scr->is_mutable = 1;
    scr->in_use = 1;
    return true;
}

void midp_image_shutdown_all(void) {
    for (int32_t i = 0; i < MIDP_MAX_IMAGES; i++) {
        midp_image_release(i);
    }
    g_pool_bytes = 0;
    g_pool_count = 0;
    g_gc_next_bytes = 2u * 1024u * 1024u;
    g_gc_next_count = 512u;
    g_gc_last_ms = 0u;
}

void midp_image_gc_begin(void) {
    for (int32_t i = 1; i < MIDP_MAX_IMAGES; i++) {
        g_images[i].gc_mark = 0;
    }
}

void midp_image_gc_mark(int32_t handle) {
    if (handle > 0 && handle < MIDP_MAX_IMAGES && g_images[handle].in_use) {
        g_images[handle].gc_mark = 1;
    }
}

void midp_image_gc_sweep(void) {
    for (int32_t i = 1; i < MIDP_MAX_IMAGES; i++) {
        if (g_images[i].in_use && !g_images[i].gc_mark) {
            midp_image_release(i);
        }
    }
    uint32_t byte_headroom = g_pool_bytes / 2u;
    if (byte_headroom < 1024u * 1024u) byte_headroom = 1024u * 1024u;
    if (byte_headroom > 2u * 1024u * 1024u) byte_headroom = 2u * 1024u * 1024u;
    g_gc_next_bytes = g_pool_bytes + byte_headroom;

    uint32_t count_headroom = g_pool_count / 2u;
    if (count_headroom < 256u) count_headroom = 256u;
    if (count_headroom > 1024u) count_headroom = 1024u;
    uint32_t next_count = g_pool_count + count_headroom;
    uint32_t cap_count = (uint32_t)(MIDP_MAX_IMAGES - 64);
    g_gc_next_count = (next_count < cap_count) ? next_count : cap_count;
    g_gc_last_ms = midp_ticks_ms();
}

bool midp_image_should_gc(void) {
    if (g_pool_count >= (uint32_t)(MIDP_MAX_IMAGES - 64)) return true;
    if (g_pool_bytes < g_gc_next_bytes && g_pool_count < g_gc_next_count) return false;
    if (g_gc_last_ms == 0u) return true;
    return (midp_ticks_ms() - g_gc_last_ms) >= 250u;
}

void midp_image_release(int32_t handle) {
    if (handle < 0 || handle >= MIDP_MAX_IMAGES) return;
    MidpImage *img = &g_images[handle];
    if (!img->in_use) return;
    if (handle > 0) {
        uint32_t sz = calc_img_bytes(img);
        if (g_pool_bytes >= sz) g_pool_bytes -= sz;
        else g_pool_bytes = 0;
        if (g_pool_count > 0) g_pool_count--;
    }
    free(img->rgb565);
    free(img->alpha);
    if (img->tex_mip != NULL) {
        for (int32_t k = 0; k < 3; k++) {
            free(img->tex_mip->rgb565[k]);
            free(img->tex_mip->alpha[k]);
        }
        free(img->tex_mip);
    }
    memset(img, 0, sizeof(*img));
}

int32_t midp_image_create_mutable(int32_t w, int32_t h, uint16_t fill_rgb565) {
    if (w <= 0 || h <= 0) return -1;
    int32_t handle = alloc_handle();
    if (handle < 0) return -1;

    size_t count = (size_t)w * (size_t)h;
    uint16_t *px = (uint16_t *)malloc(count * sizeof(uint16_t));
    if (!px) return -1;
    for (size_t i = 0; i < count; i++) px[i] = fill_rgb565;

    MidpImage *img = &g_images[handle];
    img->width = w;
    img->height = h;
    img->rgb565 = px;
    img->alpha = NULL;
    img->alpha_mode = MIDP_ALPHA_OPAQUE;
    img->is_mutable = 1;
    img->in_use = 1;
    img->gc_mark = 1;

    g_pool_bytes += calc_img_bytes(img);
    g_pool_count++;
    return handle;
}

static MidpAlphaMode classify_alpha_rgba(const uint8_t *rgba, size_t count) {
    bool has_zero = false;
    bool has_mid = false;
    for (size_t i = 0; i < count; i++) {
        uint8_t a = rgba[i * 4u + 3u];
        if (a == 0u) {
            has_zero = true;
        } else if (a < 255u) {
            has_mid = true;
            break;
        }
    }
    if (has_mid) return MIDP_ALPHA_8BIT;
    if (has_zero) return MIDP_ALPHA_BITMASK_1BIT;
    return MIDP_ALPHA_OPAQUE;
}

int32_t midp_image_create_from_encoded(const uint8_t *data, int32_t len) {
    if (!data || len <= 0) return -1;
    int w = 0, h = 0, comp = 0;
    uint8_t *rgba = stbi_load_from_memory(data, len, &w, &h, &comp, 4);
    if (!rgba || w <= 0 || h <= 0) {
        if (rgba) stbi_image_free(rgba);
        MIDP_LOG_ONCE("GFX", "Failed to decode encoded image bytes (fallback 1x1)");
        return midp_image_create_mutable(1, 1, 0x0000);
    }

    int32_t handle = alloc_handle();
    if (handle < 0) {
        stbi_image_free(rgba);
        return -1;
    }

    size_t count = (size_t)w * (size_t)h;
    MidpAlphaMode mode = classify_alpha_rgba(rgba, count);
    uint16_t *rgb565 = (uint16_t *)malloc(count * sizeof(uint16_t));
    uint8_t *alpha = (mode == MIDP_ALPHA_OPAQUE) ? NULL : (uint8_t *)malloc(count);
    if (!rgb565 || (mode != MIDP_ALPHA_OPAQUE && !alpha)) {
        free(rgb565);
        free(alpha);
        stbi_image_free(rgba);
        return -1;
    }

    for (size_t i = 0; i < count; i++) {
        uint8_t r = rgba[i * 4u + 0u];
        uint8_t g = rgba[i * 4u + 1u];
        uint8_t b = rgba[i * 4u + 2u];
        uint8_t a = rgba[i * 4u + 3u];
        rgb565[i] = midp_rgb888_to_565(r, g, b);
        if (alpha) alpha[i] = a;
    }
    stbi_image_free(rgba);

    MidpImage *img = &g_images[handle];
    img->width = w;
    img->height = h;
    img->rgb565 = rgb565;
    img->alpha = alpha;
    img->alpha_mode = (uint8_t)mode;
    img->is_mutable = 0;
    img->in_use = 1;
    img->gc_mark = 1;

    g_pool_bytes += calc_img_bytes(img);
    g_pool_count++;
    return handle;
}

int32_t midp_image_create_from_rgb(const int32_t *argb, int32_t w, int32_t h,
                                   bool process_alpha) {
    if (!argb || w <= 0 || h <= 0) return -1;
    int32_t handle = alloc_handle();
    if (handle < 0) return -1;

    size_t count = (size_t)w * (size_t)h;
    MidpAlphaMode mode = MIDP_ALPHA_OPAQUE;
    if (process_alpha) {
        bool has_zero = false;
        for (size_t i = 0; i < count; i++) {
            uint8_t a = (uint8_t)(((uint32_t)argb[i] >> 24) & 0xFFu);
            if (a == 0u) has_zero = true;
            else if (a < 255u) { mode = MIDP_ALPHA_8BIT; break; }
        }
        if (mode == MIDP_ALPHA_OPAQUE && has_zero) mode = MIDP_ALPHA_BITMASK_1BIT;
    }

    uint16_t *rgb565 = (uint16_t *)malloc(count * sizeof(uint16_t));
    uint8_t *alpha = (mode == MIDP_ALPHA_OPAQUE) ? NULL : (uint8_t *)malloc(count);
    if (!rgb565 || (mode != MIDP_ALPHA_OPAQUE && !alpha)) {
        free(rgb565);
        free(alpha);
        return -1;
    }

    for (size_t i = 0; i < count; i++) {
        uint32_t c = (uint32_t)argb[i];
        rgb565[i] = midp_argb_to_565(c);
        if (alpha) alpha[i] = (uint8_t)((c >> 24) & 0xFFu);
    }

    MidpImage *img = &g_images[handle];
    img->width = w;
    img->height = h;
    img->rgb565 = rgb565;
    img->alpha = alpha;
    img->alpha_mode = (uint8_t)mode;
    img->is_mutable = 0;
    img->in_use = 1;
    img->gc_mark = 1;

    g_pool_bytes += calc_img_bytes(img);
    g_pool_count++;
    return handle;
}

static void map_transform_coord(int32_t transform, int32_t w, int32_t h,
                                int32_t dx, int32_t dy,
                                int32_t *out_sx, int32_t *out_sy) {
    switch (transform) {
        case MIDP_TRANS_MIRROR_ROT180: *out_sx = dx;         *out_sy = h - 1 - dy; break;
        case MIDP_TRANS_MIRROR:        *out_sx = w - 1 - dx; *out_sy = dy;         break;
        case MIDP_TRANS_ROT180:        *out_sx = w - 1 - dx; *out_sy = h - 1 - dy; break;
        case MIDP_TRANS_MIRROR_ROT270: *out_sx = dy;         *out_sy = dx;         break;
        case MIDP_TRANS_ROT90:         *out_sx = dy;         *out_sy = h - 1 - dx; break;
        case MIDP_TRANS_ROT270:        *out_sx = w - 1 - dy; *out_sy = dx;         break;
        case MIDP_TRANS_MIRROR_ROT90:  *out_sx = w - 1 - dy; *out_sy = h - 1 - dx; break;
        case MIDP_TRANS_NONE:
        default:                       *out_sx = dx;         *out_sy = dy;         break;
    }
}

int32_t midp_image_create_region(int32_t src_handle, int32_t x, int32_t y,
                                 int32_t w, int32_t h, int32_t transform) {
    const MidpImage *src = midp_image_get(src_handle);
    if (!src || w <= 0 || h <= 0) return -1;
    if (x < 0 || y < 0 || x + w > src->width || y + h > src->height) return -1;

    int32_t dst_w = (transform >= 4) ? h : w;
    int32_t dst_h = (transform >= 4) ? w : h;
    int32_t handle = alloc_handle();
    if (handle < 0) return -1;

    size_t count = (size_t)dst_w * (size_t)dst_h;
    uint16_t *rgb565 = (uint16_t *)malloc(count * sizeof(uint16_t));
    uint8_t *alpha = src->alpha ? (uint8_t *)malloc(count) : NULL;
    if (!rgb565 || (src->alpha && !alpha)) {
        free(rgb565);
        free(alpha);
        return -1;
    }

    for (int32_t dy = 0; dy < dst_h; dy++) {
        for (int32_t dx = 0; dx < dst_w; dx++) {
            int32_t sx = 0, sy = 0;
            map_transform_coord(transform, w, h, dx, dy, &sx, &sy);
            size_t si = (size_t)(y + sy) * (size_t)src->width + (size_t)(x + sx);
            size_t di = (size_t)dy * (size_t)dst_w + (size_t)dx;
            rgb565[di] = src->rgb565[si];
            if (alpha) alpha[di] = src->alpha[si];
        }
    }

    MidpImage *img = &g_images[handle];
    img->width = dst_w;
    img->height = dst_h;
    img->rgb565 = rgb565;
    img->alpha = alpha;
    img->alpha_mode = src->alpha_mode;
    img->is_mutable = 0;
    img->in_use = 1;
    img->gc_mark = 1;

    g_pool_bytes += calc_img_bytes(img);
    g_pool_count++;
    return handle;
}

void midp_image_get_rgb(int32_t handle, int32_t *dst_argb, int32_t offset,
                        int32_t scanlength, int32_t x, int32_t y, int32_t w, int32_t h) {
    const MidpImage *src = midp_image_get(handle);
    if (!src || !dst_argb || w <= 0 || h <= 0) return;

    for (int32_t row = 0; row < h; row++) {
        int32_t sy = y + row;
        if (sy < 0 || sy >= src->height) continue;
        for (int32_t col = 0; col < w; col++) {
            int32_t sx = x + col;
            if (sx < 0 || sx >= src->width) continue;
            size_t si = (size_t)sy * (size_t)src->width + (size_t)sx;
            uint16_t p = src->rgb565[si];
            uint8_t r = (uint8_t)(((p >> 11) & 0x1Fu) * 255u / 31u);
            uint8_t g = (uint8_t)(((p >> 5) & 0x3Fu) * 255u / 63u);
            uint8_t b = (uint8_t)((p & 0x1Fu) * 255u / 31u);
            uint8_t a = src->alpha ? src->alpha[si] : 255u;
            dst_argb[offset + row * scanlength + col] =
                (int32_t)(((uint32_t)a << 24) | ((uint32_t)r << 16) |
                          ((uint32_t)g << 8) | (uint32_t)b);
        }
    }
}

bool midp_image_set_m3g_bytes(int32_t handle, int32_t x, int32_t y, int32_t w, int32_t h,
                              int32_t m3g_format, const uint8_t *bytes, int32_t bytes_len) {
    MidpImage *img = midp_image_slot_mut(handle);
    if (!img || !img->is_mutable || !img->rgb565 || !bytes) return false;
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > img->width || y + h > img->height) return false;

    int32_t bpp = 0;
    bool has_alpha = false;
    switch (m3g_format) {
        case 96:  bpp = 1; has_alpha = true;  break; /* ALPHA */
        case 97:  bpp = 1; has_alpha = false; break; /* LUMINANCE */
        case 98:  bpp = 2; has_alpha = true;  break; /* LUMINANCE_ALPHA */
        case 99:  bpp = 3; has_alpha = false; break; /* RGB */
        case 100: bpp = 4; has_alpha = true;  break; /* RGBA */
        default: return false;
    }

    int64_t needed = (int64_t)w * (int64_t)h * (int64_t)bpp;
    if ((int64_t)bytes_len < needed) return false;

    if (has_alpha && !img->alpha) {
        size_t total = (size_t)img->width * (size_t)img->height;
        uint8_t *abuf = (uint8_t *)malloc(total);
        if (!abuf) return false;
        memset(abuf, 0xFF, total);
        img->alpha = abuf;
        img->alpha_mode = MIDP_ALPHA_8BIT;
        if (handle > 0) g_pool_bytes += (uint32_t)total;
    }

    const uint8_t *src = bytes;
    for (int32_t row = 0; row < h; row++) {
        size_t row_off = (size_t)(y + row) * (size_t)img->width + (size_t)x;
        uint16_t *dst_px = img->rgb565 + row_off;
        uint8_t *dst_a = img->alpha ? (img->alpha + row_off) : NULL;

        if (m3g_format == 99) {
            for (int32_t col = 0; col < w; col++) {
                dst_px[col] = midp_rgb888_to_565(src[0], src[1], src[2]);
                if (dst_a) dst_a[col] = 0xFFu;
                src += 3;
            }
        } else if (m3g_format == 100) {
            for (int32_t col = 0; col < w; col++) {
                dst_px[col] = midp_rgb888_to_565(src[0], src[1], src[2]);
                if (dst_a) dst_a[col] = src[3];
                src += 4;
            }
        } else if (m3g_format == 97) {
            for (int32_t col = 0; col < w; col++) {
                uint8_t v = src[0];
                dst_px[col] = midp_rgb888_to_565(v, v, v);
                if (dst_a) dst_a[col] = 0xFFu;
                src += 1;
            }
        } else if (m3g_format == 98) {
            for (int32_t col = 0; col < w; col++) {
                uint8_t v = src[0];
                dst_px[col] = midp_rgb888_to_565(v, v, v);
                if (dst_a) dst_a[col] = src[1];
                src += 2;
            }
        } else {
            for (int32_t col = 0; col < w; col++) {
                dst_px[col] = 0xFFFFu;
                if (dst_a) dst_a[col] = src[0];
                src += 1;
            }
        }
    }
    return true;
}
