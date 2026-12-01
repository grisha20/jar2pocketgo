#ifndef MIDP_CORE_H
#define MIDP_CORE_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fixed-point Q16.16 (no hardware FPU on Allwinner F1C100s / ARM926EJ-S) */
typedef int32_t midp_fixed16_t;

#define MIDP_FIX16_ONE (1 << 16)
#define MIDP_INT_TO_FIX16(x) ((midp_fixed16_t)((int32_t)(x) << 16))
#define MIDP_FIX16_TO_INT(x) ((int32_t)((x) >> 16))

static inline midp_fixed16_t midp_fix16_mul(midp_fixed16_t a, midp_fixed16_t b) {
    return (midp_fixed16_t)(((int64_t)a * (int64_t)b) >> 16);
}

static inline midp_fixed16_t midp_fix16_div(midp_fixed16_t a, midp_fixed16_t b) {
    if (b == 0) {
        return (a >= 0) ? INT32_MAX : INT32_MIN;
    }
    return (midp_fixed16_t)(((int64_t)a << 16) / (int64_t)b);
}

/* Single-shot diagnostic logging for unimplemented/unsupported J2ME calls */
void midp_log_once_msg(uint8_t *seen_flag, const char *category, const char *detail);
void midp_diag_log(const char *category, const char *detail);

#define MIDP_LOG_ONCE(category, detail)                         \
    do {                                                        \
        static uint8_t midp_log_once_flag = 0;                  \
        if (!midp_log_once_flag) {                              \
            midp_log_once_msg(&midp_log_once_flag,              \
                              (category), (detail));            \
        }                                                       \
    } while (0)

typedef struct MidpRuntimeConfig {
    const char *game_title;
    const char *base_dir;
    int32_t virtual_width;
    int32_t virtual_height;
    int32_t scale_mode;   /* MidpScaleMode */
    int32_t softkey_mode; /* MidpSoftkeyPreset */
    uint8_t debug_hud;
    uint8_t audio_enabled;
    uint8_t midi_enabled;
    uint8_t headless;     /* 1 = offscreen test runner without visible window */
} MidpRuntimeConfig;

typedef struct MidpRuntimeStats {
    uint32_t fps_x10;
    uint32_t frame_count;
    uint32_t native_image_bytes;
    uint32_t native_image_count;
    uint32_t java_heap_used_bytes;
    uint32_t java_heap_max_bytes;
    uint32_t active_threads;
} MidpRuntimeStats;

bool midp_runtime_init(const MidpRuntimeConfig *cfg);
void midp_runtime_shutdown(void);

/* Pumps platform events, updates input/overlay, steps audio/timers, yields frame */
bool midp_runtime_tick(void);
void midp_runtime_request_quit(void);
bool midp_runtime_quit_requested(void);

uint32_t midp_ticks_ms(void);
void midp_sleep_ms(uint32_t ms);

void midp_stats_get(MidpRuntimeStats *out_stats);
void midp_stats_set_java_heap(uint32_t used_bytes, uint32_t max_bytes, uint32_t threads);

bool midp_profile_enabled(void);
void midp_profile_add_3d(uint32_t dt_ms, uint32_t draws, uint32_t tris);
void midp_profile_add_draw_rgb(uint32_t dt_ms);
void midp_profile_add_present(uint32_t total_ms, uint32_t blit_ms);
void midp_profile_add_gc(uint32_t dt_ms, int32_t is_full);

#ifdef __cplusplus
}
#endif

#endif /* MIDP_CORE_H */
