#include "midp_teavm_imports.h"
#include "midp_core.h"
#include "../gfx/midp_gfx.h"
#include "../input/midp_input.h"
#include "../storage/midp_storage.h"
#include "../audio/midp_audio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void midp_nokia_draw_pixels_u16(const MidpGraphics *g, const uint16_t *pixels,
                                       bool transparency, int32_t offset, int32_t scanlength,
                                       int32_t x, int32_t y, int32_t w, int32_t h,
                                       int32_t manipulation, int32_t format);
extern void midp_nokia_draw_polygon(const MidpGraphics *g, const int32_t *x_pts, int32_t x_off,
                                    const int32_t *y_pts, int32_t y_off, int32_t n_pts,
                                    uint32_t argb_color);
extern void midp_nokia_fill_polygon(const MidpGraphics *g, const int32_t *x_pts, int32_t x_off,
                                    const int32_t *y_pts, int32_t y_off, int32_t n_pts,
                                    uint32_t argb_color);

static void copy_utf8_str(void *src, int32_t len, char *dst, size_t cap) {
    if (!src || len <= 0 || cap == 0) {
        if (cap > 0) dst[0] = '\0';
        return;
    }
    size_t n = (size_t)len;
    if (n >= cap) n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void unpack_graphics(const void *g_state, MidpGraphics *out_g) {
    const int32_t *s = (const int32_t *)g_state;
    out_g->image_handle = s[0];
    out_g->tx           = s[1];
    out_g->ty           = s[2];
    out_g->clip_x       = s[3];
    out_g->clip_y       = s[4];
    out_g->clip_w       = s[5];
    out_g->clip_h       = s[6];
    out_g->argb         = (uint32_t)s[7];
    out_g->rgb565       = midp_argb_to_565(out_g->argb);
    out_g->stroke_style = (uint8_t)s[8];
    out_g->font_size    = (uint8_t)s[9];
}

int32_t midp_c_init(void *title_utf8, int32_t title_len, int32_t vw, int32_t vh,
                    int32_t scale, int32_t softkeys, int32_t audio, int32_t midi,
                    int32_t debug_hud) {
    static char title_buf[128];
    copy_utf8_str(title_utf8, title_len, title_buf, sizeof(title_buf));

    MidpRuntimeConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.game_title = title_buf[0] ? title_buf : "jar2pocketgo";
    cfg.base_dir = ".";
    cfg.virtual_width = vw;
    cfg.virtual_height = vh;
    cfg.scale_mode = scale;
    cfg.softkey_mode = softkeys;
    cfg.audio_enabled = audio ? 1 : 0;
    cfg.midi_enabled = midi ? 1 : 0;
    cfg.debug_hud = debug_hud ? 1 : 0;
    return midp_runtime_init(&cfg) ? 1 : 0;
}

void midp_c_shutdown(void) { midp_runtime_shutdown(); exit(0); }
int32_t midp_c_tick(void) { return midp_runtime_tick() ? 1 : 0; }
void midp_c_request_quit(void) { midp_runtime_request_quit(); }
int32_t midp_c_ticks_ms(void) { return (int32_t)midp_ticks_ms(); }
void midp_c_sleep_ms(int32_t ms) { if (ms > 0) midp_sleep_ms((uint32_t)ms); }

void midp_c_report_heap(int32_t used_bytes, int32_t max_bytes, int32_t threads) {
    midp_stats_set_java_heap((uint32_t)used_bytes, (uint32_t)max_bytes, (uint32_t)threads);
}

static uint8_t g_java_log_seen[600];
void midp_c_log_once(int32_t code, void *msg_utf8, int32_t len) {
    if (code >= 0 && code < (int32_t)sizeof(g_java_log_seen)) {
        if (g_java_log_seen[code]) return;
        g_java_log_seen[code] = 1;
    }
    char buf[256];
    copy_utf8_str(msg_utf8, len, buf, sizeof(buf));
    midp_diag_log("J2ME", buf);
}

void midp_c_present(void) { midp_gfx_present(); }
int32_t midp_c_virt_width(void) { return midp_gfx_virtual_width(); }
int32_t midp_c_virt_height(void) { return midp_gfx_virtual_height(); }

int32_t midp_c_dump_bmp(void *path_utf8, int32_t len) {
    char path[512];
    copy_utf8_str(path_utf8, len, path, sizeof(path));
    return midp_gfx_dump_bmp(path) ? 1 : 0;
}

/* Images */
int32_t midp_c_img_create_mutable(int32_t w, int32_t h) {
    return midp_image_create_mutable(w, h, 0xFFFFu);
}

int32_t midp_c_img_create_encoded(void *bytes, int32_t len) {
    return midp_image_create_from_encoded((const uint8_t *)bytes, len);
}

int32_t midp_c_img_create_rgb(void *argb, int32_t w, int32_t h, int32_t process_alpha) {
    return midp_image_create_from_rgb((const int32_t *)argb, w, h, process_alpha != 0);
}

int32_t midp_c_img_create_region(int32_t src_handle, int32_t x, int32_t y,
                                 int32_t w, int32_t h, int32_t transform) {
    return midp_image_create_region(src_handle, x, y, w, h, transform);
}

void midp_c_img_release(int32_t handle) {
    midp_image_release(handle);
}

int32_t midp_c_img_should_gc(void) {
    return midp_image_should_gc() ? 1 : 0;
}

int32_t midp_c_img_width(int32_t handle) {
    const MidpImage *im = midp_image_get(handle);
    return im ? im->width : 0;
}

int32_t midp_c_img_height(int32_t handle) {
    const MidpImage *im = midp_image_get(handle);
    return im ? im->height : 0;
}

int32_t midp_c_img_is_mutable(int32_t handle) {
    const MidpImage *im = midp_image_get(handle);
    return (im && im->is_mutable) ? 1 : 0;
}

void midp_c_img_get_rgb(int32_t handle, void *dst_argb, int32_t offset,
                        int32_t scanlength, int32_t x, int32_t y, int32_t w, int32_t h) {
    midp_image_get_rgb(handle, (int32_t *)dst_argb, offset, scanlength, x, y, w, h);
}

int32_t midp_c_img_set_m3g_bytes(int32_t handle, int32_t x, int32_t y, int32_t w, int32_t h,
                                 int32_t m3g_format, void *bytes, int32_t len) {
    return midp_image_set_m3g_bytes(handle, x, y, w, h, m3g_format, (const uint8_t *)bytes, len) ? 1 : 0;
}

/* Graphics */
void midp_c_draw_line(void *gs, int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_draw_line(&g, x1, y1, x2, y2);
}
void midp_c_draw_rect(void *gs, int32_t x, int32_t y, int32_t w, int32_t h) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_draw_rect(&g, x, y, w, h);
}
void midp_c_fill_rect(void *gs, int32_t x, int32_t y, int32_t w, int32_t h) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_fill_rect(&g, x, y, w, h);
}
void midp_c_fill_triangle(void *gs, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_fill_triangle(&g, x1, y1, x2, y2, x3, y3);
}
void midp_c_draw_round_rect(void *gs, int32_t x, int32_t y, int32_t w, int32_t h, int32_t aw, int32_t ah) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_draw_round_rect(&g, x, y, w, h, aw, ah);
}
void midp_c_fill_round_rect(void *gs, int32_t x, int32_t y, int32_t w, int32_t h, int32_t aw, int32_t ah) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_fill_round_rect(&g, x, y, w, h, aw, ah);
}
void midp_c_draw_arc(void *gs, int32_t x, int32_t y, int32_t w, int32_t h, int32_t sa, int32_t aa) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_draw_arc(&g, x, y, w, h, sa, aa);
}
void midp_c_fill_arc(void *gs, int32_t x, int32_t y, int32_t w, int32_t h, int32_t sa, int32_t aa) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_fill_arc(&g, x, y, w, h, sa, aa);
}
void midp_c_draw_image(void *gs, int32_t img_handle, int32_t x, int32_t y, int32_t anchor) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_draw_image(&g, img_handle, x, y, anchor);
}
void midp_c_draw_region(void *gs, int32_t img_handle, int32_t xs, int32_t ys, int32_t w, int32_t h,
                        int32_t tr, int32_t xd, int32_t yd, int32_t anchor) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_draw_region(&g, img_handle, xs, ys, w, h, tr, xd, yd, anchor);
}
void midp_c_draw_rgb(void *gs, void *rgb, int32_t off, int32_t scan, int32_t x, int32_t y,
                     int32_t w, int32_t h, int32_t pa) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_draw_rgb(&g, (const int32_t *)rgb, off, scan, x, y, w, h, pa != 0);
}
void midp_c_copy_area(void *gs, int32_t xs, int32_t ys, int32_t w, int32_t h, int32_t xd, int32_t yd, int32_t a) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_copy_area(&g, xs, ys, w, h, xd, yd, a);
}
int32_t midp_c_font_height(int32_t size) { return midp_font_height((MidpFontSize)size); }
int32_t midp_c_font_baseline(int32_t size) { return midp_font_baseline((MidpFontSize)size); }
int32_t midp_c_font_width(int32_t size, void *utf8, int32_t len) {
    return midp_font_utf8_width((MidpFontSize)size, (const char *)utf8, len);
}
void midp_c_draw_utf8(void *gs, void *utf8, int32_t len, int32_t x, int32_t y, int32_t anchor) {
    MidpGraphics g; unpack_graphics(gs, &g); midp_draw_utf8(&g, (const char *)utf8, len, x, y, anchor);
}

/* Nokia */
void midp_c_nokia_draw_pixels_u16(void *gs, void *pixels, int32_t transp, int32_t off, int32_t scan,
                                  int32_t x, int32_t y, int32_t w, int32_t h, int32_t manip, int32_t fmt) {
    MidpGraphics g; unpack_graphics(gs, &g);
    midp_nokia_draw_pixels_u16(&g, (const uint16_t *)pixels, transp != 0, off, scan, x, y, w, h, manip, fmt);
}
void midp_c_nokia_draw_polygon(void *gs, void *xs, int32_t x_off, void *ys, int32_t y_off, int32_t n, int32_t argb) {
    MidpGraphics g; unpack_graphics(gs, &g);
    midp_nokia_draw_polygon(&g, (const int32_t *)xs, x_off, (const int32_t *)ys, y_off, n, (uint32_t)argb);
}
void midp_c_nokia_fill_polygon(void *gs, void *xs, int32_t x_off, void *ys, int32_t y_off, int32_t n, int32_t argb) {
    MidpGraphics g; unpack_graphics(gs, &g);
    midp_nokia_fill_polygon(&g, (const int32_t *)xs, x_off, (const int32_t *)ys, y_off, n, (uint32_t)argb);
}

/* Input */
int32_t midp_c_input_poll(void *out_pair) {
    MidpKeyEvent evt;
    if (!midp_input_pop_event(&evt)) return 0;
    int32_t *p = (int32_t *)out_pair;
    p[0] = evt.key_code;
    p[1] = evt.is_pressed ? (evt.is_repeat ? 2 : 1) : 0;
    return 1;
}
int32_t midp_c_input_gc_states(void) { return (int32_t)midp_input_get_gamecanvas_states(); }
int32_t midp_c_input_game_action(int32_t key_code) { return midp_input_get_game_action(key_code); }
int32_t midp_c_input_key_code(int32_t game_action) { return midp_input_get_key_code(game_action); }
void midp_c_input_inject_phys(int32_t btn, int32_t pressed) {
    midp_input_on_physical_button((MidpPhysicalButton)btn, pressed != 0,
                                  midp_gfx_get_scale_mode() == MIDP_SCALE_ROTATE90);
}

/* Storage */
int32_t midp_c_pak_exists(void *path_utf8, int32_t path_len) {
    char p[512]; copy_utf8_str(path_utf8, path_len, p, sizeof(p));
    return midp_pak_exists(p) ? 1 : 0;
}
void *midp_c_pak_read(void *path_utf8, int32_t path_len, void *out_size_i32) {
    char p[512]; copy_utf8_str(path_utf8, path_len, p, sizeof(p));
    uint32_t sz = 0;
    uint8_t *buf = midp_pak_read_alloc(p, &sz);
    if (out_size_i32) *(int32_t *)out_size_i32 = (int32_t)sz;
    return buf;
}
void midp_c_pak_free(void *ptr) { midp_pak_free((uint8_t *)ptr); }

int32_t midp_c_rms_open(void *name_utf8, int32_t name_len, int32_t create_if_missing) {
    char nm[128]; copy_utf8_str(name_utf8, name_len, nm, sizeof(nm));
    return midp_rms_open(nm, create_if_missing != 0);
}
void midp_c_rms_close(int32_t h) { midp_rms_close(h); }
int32_t midp_c_rms_delete_store(void *name_utf8, int32_t name_len) {
    char nm[128]; copy_utf8_str(name_utf8, name_len, nm, sizeof(nm));
    return midp_rms_delete_store(nm) ? 1 : 0;
}
int32_t midp_c_rms_num_records(int32_t h) { return midp_rms_get_num_records(h); }
int32_t midp_c_rms_next_id(int32_t h) { return midp_rms_get_next_record_id(h); }
int32_t midp_c_rms_get_size(int32_t h, int32_t id) { return midp_rms_get_size(h, id); }
int32_t midp_c_rms_get_record(int32_t h, int32_t id, void *buf, int32_t max_len) {
    return midp_rms_get_record(h, id, (uint8_t *)buf, max_len);
}
int32_t midp_c_rms_add_record(int32_t h, void *buf, int32_t len) {
    return midp_rms_add_record(h, (const uint8_t *)buf, len);
}
int32_t midp_c_rms_set_record(int32_t h, int32_t id, void *buf, int32_t len) {
    return midp_rms_set_record(h, id, (const uint8_t *)buf, len) ? 1 : 0;
}
int32_t midp_c_rms_delete_record(int32_t h, int32_t id) {
    return midp_rms_delete_record(h, id) ? 1 : 0;
}
int32_t midp_c_rms_list_ids(int32_t h, void *out_ids, int32_t max_ids) {
    return midp_rms_list_ids(h, (int32_t *)out_ids, max_ids);
}
int32_t midp_c_rms_list_stores(void *out_utf8, int32_t cap, void *out_bytes_i32) {
    return midp_rms_list_stores((uint8_t *)out_utf8, cap, (int32_t *)out_bytes_i32);
}

/* Audio */
int32_t midp_c_audio_play_tone(int32_t note, int32_t dur_ms, int32_t vol) {
    return midp_audio_play_tone(note, dur_ms, vol) ? 1 : 0;
}
int32_t midp_c_audio_create(void *data, int32_t len, void *mime_utf8, int32_t mime_len) {
    char mime[64]; copy_utf8_str(mime_utf8, mime_len, mime, sizeof(mime));
    return midp_audio_player_create((const uint8_t *)data, len, mime);
}
void midp_c_audio_realize(int32_t h) { midp_audio_player_realize(h); }
void midp_c_audio_prefetch(int32_t h) { midp_audio_player_prefetch(h); }
void midp_c_audio_start(int32_t h) { midp_audio_player_start(h); }
void midp_c_audio_stop(int32_t h) { midp_audio_player_stop(h); }
void midp_c_audio_close(int32_t h) { midp_audio_player_close(h); }
void midp_c_audio_set_loop(int32_t h, int32_t count) { midp_audio_player_set_loop_count(h, count); }
void midp_c_audio_set_vol(int32_t h, int32_t level) { midp_audio_player_set_volume(h, level); }
int32_t midp_c_audio_get_state(int32_t h) { return midp_audio_player_get_state(h); }

int32_t midp_c_zlib_inflate(void *src, int32_t src_len, void *dst, int32_t dst_cap) {
    return midp_zlib_inflate((const uint8_t *)src, src_len, (uint8_t *)dst, dst_cap);
}
