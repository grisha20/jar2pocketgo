#ifndef MIDP_TEAVM_IMPORTS_H
#define MIDP_TEAVM_IMPORTS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Core / Lifecycle */
int32_t midp_c_init(void *title_utf8, int32_t title_len, int32_t vw, int32_t vh,
                    int32_t scale, int32_t softkeys, int32_t audio, int32_t midi,
                    int32_t debug_hud);
void midp_c_shutdown(void);
int32_t midp_c_tick(void);
void midp_c_request_quit(void);
int32_t midp_c_ticks_ms(void);
void midp_c_sleep_ms(int32_t ms);
void midp_c_report_heap(int32_t used_bytes, int32_t max_bytes, int32_t threads);
bool midp_profile_enabled(void);
uint32_t midp_ticks_ms(void);
void midp_profile_add_gc(uint32_t dt_ms, int32_t is_full);
void midp_c_log_once(int32_t code, void *msg_utf8, int32_t len);
void midp_c_present(void);
int32_t midp_c_virt_width(void);
int32_t midp_c_virt_height(void);
int32_t midp_c_dump_bmp(void *path_utf8, int32_t len);

/* Images */
int32_t midp_c_img_create_mutable(int32_t w, int32_t h);
int32_t midp_c_img_create_encoded(void *bytes, int32_t len);
int32_t midp_c_img_create_rgb(void *argb, int32_t w, int32_t h, int32_t process_alpha);
int32_t midp_c_img_create_region(int32_t src_handle, int32_t x, int32_t y,
                                 int32_t w, int32_t h, int32_t transform);
void midp_c_img_release(int32_t handle);
void midp_image_gc_begin(void);
void midp_image_gc_mark(int32_t handle);
void midp_image_gc_sweep(void);
int32_t midp_c_img_should_gc(void);
int32_t midp_c_img_width(int32_t handle);
int32_t midp_c_img_height(int32_t handle);
int32_t midp_c_img_is_mutable(int32_t handle);
void midp_c_img_get_rgb(int32_t handle, void *dst_argb, int32_t offset,
                        int32_t scanlength, int32_t x, int32_t y, int32_t w, int32_t h);
int32_t midp_c_img_set_m3g_bytes(int32_t handle, int32_t x, int32_t y, int32_t w, int32_t h,
                                 int32_t m3g_format, void *bytes, int32_t len);
int32_t midp_c_zlib_inflate(void *src, int32_t src_len, void *dst, int32_t dst_cap);

/* Graphics */
void midp_c_draw_line(void *g_state, int32_t x1, int32_t y1, int32_t x2, int32_t y2);
void midp_c_draw_rect(void *g_state, int32_t x, int32_t y, int32_t w, int32_t h);
void midp_c_fill_rect(void *g_state, int32_t x, int32_t y, int32_t w, int32_t h);
void midp_c_fill_triangle(void *g_state, int32_t x1, int32_t y1,
                          int32_t x2, int32_t y2, int32_t x3, int32_t y3);
void midp_c_draw_round_rect(void *g_state, int32_t x, int32_t y,
                            int32_t w, int32_t h, int32_t arc_w, int32_t arc_h);
void midp_c_fill_round_rect(void *g_state, int32_t x, int32_t y,
                            int32_t w, int32_t h, int32_t arc_w, int32_t arc_h);
void midp_c_draw_arc(void *g_state, int32_t x, int32_t y, int32_t w, int32_t h,
                     int32_t start_angle, int32_t arc_angle);
void midp_c_fill_arc(void *g_state, int32_t x, int32_t y, int32_t w, int32_t h,
                     int32_t start_angle, int32_t arc_angle);
void midp_c_draw_image(void *g_state, int32_t img_handle, int32_t x, int32_t y, int32_t anchor);
void midp_c_draw_region(void *g_state, int32_t img_handle, int32_t x_src, int32_t y_src,
                        int32_t w, int32_t h, int32_t transform,
                        int32_t x_dst, int32_t y_dst, int32_t anchor);
void midp_c_draw_rgb(void *g_state, void *rgb_data, int32_t offset, int32_t scanlength,
                     int32_t x, int32_t y, int32_t w, int32_t h, int32_t process_alpha);
void midp_c_copy_area(void *g_state, int32_t x_src, int32_t y_src, int32_t w, int32_t h,
                      int32_t x_dst, int32_t y_dst, int32_t anchor);
int32_t midp_c_font_height(int32_t size);
int32_t midp_c_font_baseline(int32_t size);
int32_t midp_c_font_width(int32_t size, void *utf8, int32_t len);
void midp_c_draw_utf8(void *g_state, void *utf8, int32_t len, int32_t x, int32_t y, int32_t anchor);

/* Nokia DirectGraphics */
void midp_c_nokia_draw_pixels_u16(void *g_state, void *pixels, int32_t transp,
                                  int32_t off, int32_t scan, int32_t x, int32_t y,
                                  int32_t w, int32_t h, int32_t manip, int32_t fmt);
void midp_c_nokia_draw_polygon(void *g_state, void *xs, int32_t x_off,
                               void *ys, int32_t y_off, int32_t n, int32_t argb);
void midp_c_nokia_fill_polygon(void *g_state, void *xs, int32_t x_off,
                               void *ys, int32_t y_off, int32_t n, int32_t argb);

/* Input */
int32_t midp_c_input_poll(void *out_pair);
int32_t midp_c_input_gc_states(void);
int32_t midp_c_input_game_action(int32_t key_code);
int32_t midp_c_input_key_code(int32_t game_action);
void midp_c_input_inject_phys(int32_t btn, int32_t pressed);

/* Storage */
int32_t midp_c_pak_exists(void *path_utf8, int32_t path_len);
void *midp_c_pak_read(void *path_utf8, int32_t path_len, void *out_size_i32);
void midp_c_pak_free(void *ptr);

int32_t midp_c_rms_open(void *name_utf8, int32_t name_len, int32_t create_if_missing);
void midp_c_rms_close(int32_t handle);
int32_t midp_c_rms_delete_store(void *name_utf8, int32_t name_len);
int32_t midp_c_rms_num_records(int32_t handle);
int32_t midp_c_rms_next_id(int32_t handle);
int32_t midp_c_rms_get_size(int32_t handle, int32_t rec_id);
int32_t midp_c_rms_get_record(int32_t handle, int32_t rec_id, void *buf, int32_t max_len);
int32_t midp_c_rms_add_record(int32_t handle, void *buf, int32_t len);
int32_t midp_c_rms_set_record(int32_t handle, int32_t rec_id, void *buf, int32_t len);
int32_t midp_c_rms_delete_record(int32_t handle, int32_t rec_id);
int32_t midp_c_rms_list_ids(int32_t handle, void *out_ids, int32_t max_ids);
int32_t midp_c_rms_list_stores(void *out_utf8, int32_t cap, void *out_bytes_i32);

/* Audio */
int32_t midp_c_audio_play_tone(int32_t note, int32_t dur_ms, int32_t vol);
int32_t midp_c_audio_create(void *data, int32_t len, void *mime_utf8, int32_t mime_len);
void midp_c_audio_realize(int32_t handle);
void midp_c_audio_prefetch(int32_t handle);
void midp_c_audio_start(int32_t handle);
void midp_c_audio_stop(int32_t handle);
void midp_c_audio_close(int32_t handle);
void midp_c_audio_set_loop(int32_t handle, int32_t count);
void midp_c_audio_set_vol(int32_t handle, int32_t level);
int32_t midp_c_audio_get_state(int32_t handle);

#ifdef __cplusplus
}
#endif

#endif /* MIDP_TEAVM_IMPORTS_H */
