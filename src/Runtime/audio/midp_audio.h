#ifndef MIDP_AUDIO_H
#define MIDP_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MIDP_AUDIO_SAMPLE_RATE 22050
#define MIDP_AUDIO_CHANNELS    1
#define MIDP_AUDIO_BUFFER_LEN  1024

typedef enum MidpPlayerState {
    MIDP_PLAYER_CLOSED     = 0,
    MIDP_PLAYER_UNREALIZED = 100,
    MIDP_PLAYER_REALIZED   = 200,
    MIDP_PLAYER_PREFETCHED = 300,
    MIDP_PLAYER_STARTED    = 400
} MidpPlayerState;

typedef enum MidpAudioKind {
    MIDP_AUDIO_STUB = 0,
    MIDP_AUDIO_TONE = 1,
    MIDP_AUDIO_WAV  = 2,
    MIDP_AUDIO_MIDI = 3
} MidpAudioKind;

bool midp_audio_init(bool enable_audio, bool enable_midi);
void midp_audio_shutdown(void);

/* Manager.playTone(note, duration, volume) — integer square-wave synth */
bool midp_audio_play_tone(int32_t midi_note, int32_t duration_ms, int32_t volume_0_100);

/* J2ME Player handles (> 0) */
int32_t midp_audio_player_create(const uint8_t *data, int32_t len, const char *mime_type);
void midp_audio_player_realize(int32_t handle);
void midp_audio_player_prefetch(int32_t handle);
void midp_audio_player_start(int32_t handle);
void midp_audio_player_stop(int32_t handle);
void midp_audio_player_close(int32_t handle);
void midp_audio_player_set_loop_count(int32_t handle, int32_t count);
void midp_audio_player_set_volume(int32_t handle, int32_t level_0_100);
int32_t midp_audio_player_get_state(int32_t handle);

/* Integer mixer callback invoked by platform audio thread (no floats) */
void midp_audio_mix_s16(int16_t *out_samples, int32_t sample_count);

#ifdef __cplusplus
}
#endif

#endif /* MIDP_AUDIO_H */
