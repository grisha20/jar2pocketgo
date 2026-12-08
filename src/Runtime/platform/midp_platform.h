#ifndef MIDP_PLATFORM_H
#define MIDP_PLATFORM_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*MidpAudioCallback)(int16_t *samples, int32_t count);

bool midp_plat_init(const char *window_title, int32_t hw_w, int32_t hw_h, bool headless);
void midp_plat_shutdown(void);

/* Uploads 320x240 RGB565 frame to SDL 1.2 surface (miyoo) or host DIB (host) */
void midp_plat_blit_rgb565(const uint16_t *pixels, int32_t width, int32_t height);

/* Optional zero-copy direct framebuffer lock (returns NULL if unsupported) */
uint16_t *midp_plat_lock_fb(int32_t *out_pitch_pixels);
void midp_plat_unlock_and_flip(void);

/* Pumps OS/SDL events and dispatches mapped buttons to midp_input */
bool midp_plat_poll_events(bool rotate90_active);

uint32_t midp_plat_ticks_ms(void);
void midp_plat_sleep_ms(uint32_t ms);

bool midp_plat_audio_start(int32_t sample_rate, int32_t buffer_samples, MidpAudioCallback cb);
void midp_plat_audio_stop(void);
void midp_plat_audio_lock(void);
void midp_plat_audio_unlock(void);

int midp_plat_fsync_fd(int fd);

#ifdef __cplusplus
}
#endif

#endif /* MIDP_PLATFORM_H */
