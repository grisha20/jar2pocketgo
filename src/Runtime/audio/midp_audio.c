#include "midp_audio.h"
#include "../core/midp_core.h"
#include "../platform/midp_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void *amrnb_dec_init(void);
extern void amrnb_dec_decode(void *state, const uint8_t *in, int16_t *out, int bfi);
extern void amrnb_dec_exit(void *state);

#define MAX_PLAYERS    32
#define MAX_MIDI_VOICES 12
#define MAX_MIDI_TRACKS 16

/* Exact Q0.32 phase increments for MIDI notes 0..127 at 22050 Hz */
static const uint32_t g_note_step_q32[128] = {
    0x00184CBBu, 0x0019BEA3u, 0x001B4689u, 0x001CE5BDu, 0x001E9DA2u, 0x00206FAEu, 0x00225D72u, 0x00246891u,
    0x002692CCu, 0x0028DDFCu, 0x002B4C16u, 0x002DDF2Eu, 0x00309977u, 0x00337D46u, 0x00368D12u, 0x0039CB7Au,
    0x003D3B43u, 0x0040DF5Du, 0x0044BAE3u, 0x0048D122u, 0x004D2598u, 0x0051BBF7u, 0x0056982Bu, 0x005BBE5Bu,
    0x006132EEu, 0x0066FA8Bu, 0x006D1A25u, 0x007396F5u, 0x007A7687u, 0x0081BEBAu, 0x008975C6u, 0x0091A245u,
    0x009A4B30u, 0x00A377EEu, 0x00AD3057u, 0x00B77CB7u, 0x00C265DBu, 0x00CDF517u, 0x00DA3449u, 0x00E72DE9u,
    0x00F4ED0Du, 0x01037D73u, 0x0112EB8Du, 0x01234489u, 0x01349660u, 0x0146EFDDu, 0x015A60ADu, 0x016EF96Eu,
    0x0184CBB7u, 0x019BEA2Eu, 0x01B46893u, 0x01CE5BD3u, 0x01E9DA1Au, 0x0206FAE6u, 0x0225D71Au, 0x02468913u,
    0x02692CC0u, 0x028DDFB9u, 0x02B4C15Bu, 0x02DDF2DCu, 0x309976Eu,  0x0337D45Bu, 0x0368D125u, 0x039CB7A6u,
    0x03D3B434u, 0x040DF5CDu, 0x044BAE34u, 0x048D1225u, 0x04D2597Fu, 0x051BBF73u, 0x056982B5u, 0x05BBE5B7u,
    0x06132EDCu, 0x066FA8B7u, 0x06D1A24Au, 0x07396F4Bu, 0x07A76869u, 0x081BEB99u, 0x08975C67u, 0x091A244Au,
    0x09A4B2FFu, 0x0A377EE6u, 0x0AD3056Bu, 0x0B77CB6Eu, 0x0C265DB8u, 0x0CDF516Eu, 0x0DA34494u, 0x0E72DE96u,
    0x0F4ED0D2u, 0x1037D732u, 0x112EB8CFu, 0x12344895u, 0x134965FDu, 0x146EFDCBu, 0x15A60AD5u, 0x16EF96DDu,
    0x184CBB70u, 0x19BEA2DBu, 0x1B468929u, 0x1CE5BD2Cu, 0x1E9DA1A4u, 0x206FAE65u, 0x225D719Du, 0x24689129u,
    0x2692CBFBu, 0x28DDFB97u, 0x2B4C15ABu, 0x2DDF2DB9u, 0x309976DFu, 0x337D45B6u, 0x368D1251u, 0x39CB7A59u,
    0x3D3B4348u, 0x40DF5CC9u, 0x44BAE33Au, 0x48D12253u, 0x4D2597F5u, 0x51BBF72Du, 0x56982B55u, 0x5BBE5B72u,
    0x6132EDBEu, 0x66FA8B6Cu, 0x6D1A24A2u, 0x7396F4B2u, 0x7A768690u, 0x81BEB993u, 0x8975C675u, 0x91A244A5u
};

typedef struct ToneVoice {
    bool active;
    uint32_t phase;
    uint32_t step;
    int32_t remaining_samples;
    int32_t amplitude;
} ToneVoice;

typedef struct MidiVoice {
    bool active;
    bool released;
    uint8_t channel;
    uint8_t note;
    uint8_t program;
    uint32_t phase;
    uint32_t step;
    int32_t env_q12;
} MidiVoice;

typedef struct MidiTrackState {
    const uint8_t *start;
    const uint8_t *end;
    const uint8_t *cur;
    uint32_t delta_ticks;
    uint8_t running_status;
    bool ended;
} MidiTrackState;

typedef struct AudioPlayer {
    bool in_use;
    MidpAudioKind kind;
    MidpPlayerState state;
    int32_t loop_count;
    int32_t loops_left;
    int32_t volume_0_100;

    /* WAV PCM (converted/stored as mono S16, resampled at mix time) */
    const uint8_t *raw_data;
    int32_t raw_len;
    int16_t *pcm_samples;
    uint32_t pcm_frames;
    uint32_t pcm_sample_rate;
    uint32_t pcm_pos_q12;
    uint32_t pcm_step_q12;

    /* SMF MIDI state */
    uint8_t *midi_buf;
    int32_t midi_len;
    uint16_t ppqn;
    uint32_t us_per_quarter;
    uint32_t samples_per_tick_q8;
    uint32_t tick_accum_q8;
    uint16_t num_tracks;
    uint8_t chan_prog[16];
    MidiTrackState tracks[MAX_MIDI_TRACKS];
    MidiVoice voices[MAX_MIDI_VOICES];
} AudioPlayer;

static bool g_audio_enabled = true;
static bool g_midi_enabled = true;
static bool g_log_audio = false;
static ToneVoice g_tone;
static AudioPlayer g_players[MAX_PLAYERS];
static uint32_t g_noise_lfsr = 0xACE1u;

static inline uint16_t rd_u16_le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline uint32_t rd_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint16_t rd_u16_be(const uint8_t *p) {
    return ((uint16_t)p[0] << 8) | (uint16_t)p[1];
}
static inline uint32_t rd_u32_be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t read_vlq(const uint8_t **cur, const uint8_t *end) {
    uint32_t v = 0;
    for (int i = 0; i < 4 && *cur < end; i++) {
        uint8_t b = *(*cur)++;
        v = (v << 7) | (uint32_t)(b & 0x7Fu);
        if ((b & 0x80u) == 0u) break;
    }
    return v;
}

static void midi_reset_playback(AudioPlayer *pl) {
    memset(pl->voices, 0, sizeof(pl->voices));
    memset(pl->chan_prog, 0, sizeof(pl->chan_prog));
    pl->us_per_quarter = 500000u; /* 120 BPM */
    uint32_t pp = pl->ppqn ? pl->ppqn : 96u;
    pl->samples_per_tick_q8 = (uint32_t)(((uint64_t)pl->us_per_quarter * MIDP_AUDIO_SAMPLE_RATE * 256ULL) /
                                         ((uint64_t)pp * 1000000ULL));
    if (pl->samples_per_tick_q8 < 1u) pl->samples_per_tick_q8 = 1u;
    pl->tick_accum_q8 = 0;

    for (uint16_t i = 0; i < pl->num_tracks; i++) {
        pl->tracks[i].cur = pl->tracks[i].start;
        pl->tracks[i].running_status = 0;
        pl->tracks[i].ended = false;
        pl->tracks[i].delta_ticks = read_vlq(&pl->tracks[i].cur, pl->tracks[i].end);
    }
}

static bool parse_midi(AudioPlayer *pl, const uint8_t *data, int32_t len) {
    if (!data || len < 14 || memcmp(data, "MThd", 4) != 0) return false;
    uint32_t hdr_len = rd_u32_be(data + 4);
    if (hdr_len < 6 || 8 + (int32_t)hdr_len > len) return false;
    uint16_t ntrks = rd_u16_be(data + 10);
    uint16_t division = rd_u16_be(data + 12);
    if (division & 0x8000u) division = 96u;

    pl->midi_buf = (uint8_t *)malloc((size_t)len);
    if (!pl->midi_buf) return false;
    memcpy(pl->midi_buf, data, (size_t)len);
    pl->midi_len = len;
    pl->ppqn = division ? division : 96u;

    const uint8_t *p = pl->midi_buf + 8 + hdr_len;
    const uint8_t *end = pl->midi_buf + len;
    uint16_t loaded = 0;
    for (uint16_t t = 0; t < ntrks && p + 8 <= end; t++) {
        uint32_t tlen = rd_u32_be(p + 4);
        const uint8_t *tstart = p + 8;
        const uint8_t *tend = (tstart + tlen <= end) ? (tstart + tlen) : end;
        if (memcmp(p, "MTrk", 4) == 0 && loaded < MAX_MIDI_TRACKS) {
            pl->tracks[loaded].start = tstart;
            pl->tracks[loaded].end = tend;
            loaded++;
        }
        p = tend;
    }
    if (loaded == 0) {
        free(pl->midi_buf);
        pl->midi_buf = NULL;
        return false;
    }
    pl->num_tracks = loaded;
    midi_reset_playback(pl);
    return true;
}

static bool parse_wav(AudioPlayer *pl, const uint8_t *data, int32_t len) {
    if (!data || len < 44) return false;
    if (memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) return false;

    uint16_t fmt = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    const uint8_t *pcm = NULL;
    uint32_t pcm_bytes = 0;

    int32_t off = 12;
    while (off + 8 <= len) {
        uint32_t csize = rd_u32_le(data + off + 4);
        const uint8_t *cdata = data + off + 8;
        if (off + 8 + (int32_t)csize > len) csize = (uint32_t)(len - off - 8);
        if (memcmp(data + off, "fmt ", 4) == 0 && csize >= 16) {
            fmt = rd_u16_le(cdata);
            channels = rd_u16_le(cdata + 2);
            rate = rd_u32_le(cdata + 4);
            bits = rd_u16_le(cdata + 14);
        } else if (memcmp(data + off, "data", 4) == 0) {
            pcm = cdata;
            pcm_bytes = csize;
            break;
        }
        off += 8 + (int32_t)((csize + 1u) & ~1u);
    }
    if (fmt != 1 || !pcm || pcm_bytes == 0 || rate == 0 ||
        (channels != 1 && channels != 2) || (bits != 8 && bits != 16)) {
        return false;
    }

    uint32_t frame_bytes = (uint32_t)channels * (uint32_t)(bits >> 3);
    uint32_t frames = pcm_bytes / frame_bytes;
    int16_t *out = (int16_t *)malloc((size_t)frames * sizeof(int16_t));
    if (!out) return false;

    for (uint32_t i = 0; i < frames; i++) {
        const uint8_t *fp = pcm + i * frame_bytes;
        int32_t acc = 0;
        for (uint16_t c = 0; c < channels; c++) {
            if (bits == 8) {
                acc += ((int32_t)fp[c] - 128) << 8;
            } else {
                acc += (int16_t)rd_u16_le(fp + c * 2u);
            }
        }
        out[i] = (int16_t)(acc / channels);
    }

    pl->pcm_samples = out;
    pl->pcm_frames = frames;
    pl->pcm_sample_rate = rate;
    pl->pcm_pos_q12 = 0;
    pl->pcm_step_q12 = (uint32_t)(((uint64_t)rate << 12) / MIDP_AUDIO_SAMPLE_RATE);
    if (pl->pcm_step_q12 == 0) pl->pcm_step_q12 = 1u;
    return true;
}

static bool parse_amr(AudioPlayer *pl, const uint8_t *data, int32_t len) {
    /* 3GPP AMR-NB IETF storage payload lengths by frame type (0..15) */
    static const uint8_t k_amr_ft_sizes[16] = {
        12, 13, 15, 17, 19, 20, 26, 31, 5, 0, 0, 0, 0, 0, 0, 0
    };
    if (!data || len < 7 || memcmp(data, "#!AMR\n", 6) != 0) return false;

    uint32_t frames = 0;
    int32_t pos = 6;
    while (pos < len && frames < 15000u) {
        uint8_t ft = (data[pos] >> 3) & 0x0Fu;
        if (ft > 8u && ft != 15u) break;
        int32_t flen = 1 + (int32_t)k_amr_ft_sizes[ft];
        if (pos + flen > len) break;
        frames++;
        pos += flen;
    }
    if (frames == 0) return false;

    int16_t *out = (int16_t *)calloc((size_t)frames * 160u, sizeof(int16_t));
    if (!out) return false;

    void *dec = amrnb_dec_init();
    if (!dec) {
        free(out);
        return false;
    }

    pos = 6;
    for (uint32_t f = 0; f < frames; f++) {
        uint8_t ft = (data[pos] >> 3) & 0x0Fu;
        int32_t flen = 1 + (int32_t)k_amr_ft_sizes[ft];
        amrnb_dec_decode(dec, data + pos, out + f * 160u, 0);
        pos += flen;
    }
    amrnb_dec_exit(dec);

    pl->pcm_samples = out;
    pl->pcm_frames = frames * 160u;
    pl->pcm_sample_rate = 8000u;
    pl->pcm_pos_q12 = 0;
    pl->pcm_step_q12 = (uint32_t)((8000ULL << 12) / MIDP_AUDIO_SAMPLE_RATE);
    if (pl->pcm_step_q12 == 0) pl->pcm_step_q12 = 1u;
    return true;
}

static void midi_note_on(AudioPlayer *pl, uint8_t ch, uint8_t note, uint8_t vel) {
    uint8_t n7 = note & 0x7Fu;
    uint8_t ch4 = ch & 0x0Fu;
    if (vel == 0) {
        for (int i = 0; i < MAX_MIDI_VOICES; i++) {
            if (pl->voices[i].active && pl->voices[i].channel == ch4 && pl->voices[i].note == n7) {
                pl->voices[i].released = true;
            }
        }
        return;
    }
    int slot = -1;
    int rel_idx = -1;
    int rel_lowest_env = 0x7FFFFFFF;
    int lowest_env = 0x7FFFFFFF;
    int lowest_idx = 0;
    for (int i = 0; i < MAX_MIDI_VOICES; i++) {
        if (pl->voices[i].active && pl->voices[i].channel == ch4 && pl->voices[i].note == n7) {
            slot = i;
            break;
        }
        if (!pl->voices[i].active) {
            if (slot < 0) slot = i;
        } else {
            if (pl->voices[i].released && pl->voices[i].env_q12 < rel_lowest_env) {
                rel_lowest_env = pl->voices[i].env_q12;
                rel_idx = i;
            }
            if (pl->voices[i].env_q12 < lowest_env) {
                lowest_env = pl->voices[i].env_q12;
                lowest_idx = i;
            }
        }
    }
    if (slot < 0) slot = (rel_idx >= 0) ? rel_idx : lowest_idx;
    pl->voices[slot].active = true;
    pl->voices[slot].released = false;
    pl->voices[slot].channel = ch4;
    pl->voices[slot].note = n7;
    pl->voices[slot].program = pl->chan_prog[ch4];
    pl->voices[slot].phase = 0;
    pl->voices[slot].step = g_note_step_q32[n7];
    int32_t env = ((int32_t)vel * 4096) / 127;
    if (env < 512) env = 512;
    pl->voices[slot].env_q12 = env;
}

static void midi_step_tick(AudioPlayer *pl) {
    bool any_alive = false;
    for (uint16_t t = 0; t < pl->num_tracks; t++) {
        MidiTrackState *tr = &pl->tracks[t];
        if (tr->ended) continue;
        any_alive = true;
        if (tr->delta_ticks > 0) {
            tr->delta_ticks--;
        }
        while (!tr->ended && tr->delta_ticks == 0 && tr->cur < tr->end) {
            uint8_t status = *tr->cur;
            if (status & 0x80u) {
                tr->cur++;
                if (status < 0xF0u) tr->running_status = status;
            } else {
                status = tr->running_status;
            }

            if (status == 0xFFu) {
                if (tr->cur >= tr->end) { tr->ended = true; break; }
                uint8_t meta = *tr->cur++;
                uint32_t mlen = read_vlq(&tr->cur, tr->end);
                if (meta == 0x2Fu) {
                    tr->ended = true;
                    break;
                }
                if (meta == 0x51u && mlen == 3 && tr->cur + 3 <= tr->end) {
                    pl->us_per_quarter = ((uint32_t)tr->cur[0] << 16) |
                                         ((uint32_t)tr->cur[1] << 8) |
                                         (uint32_t)tr->cur[2];
                    uint32_t pp = pl->ppqn ? pl->ppqn : 96u;
                    pl->samples_per_tick_q8 = (uint32_t)(((uint64_t)pl->us_per_quarter * MIDP_AUDIO_SAMPLE_RATE * 256ULL) /
                                                         ((uint64_t)pp * 1000000ULL));
                    if (pl->samples_per_tick_q8 < 1u) pl->samples_per_tick_q8 = 1u;
                }
                tr->cur = (tr->cur + mlen <= tr->end) ? (tr->cur + mlen) : tr->end;
            } else if (status == 0xF0u || status == 0xF7u) {
                uint32_t slen = read_vlq(&tr->cur, tr->end);
                tr->cur = (tr->cur + slen <= tr->end) ? (tr->cur + slen) : tr->end;
            } else {
                uint8_t type = status & 0xF0u;
                uint8_t ch = status & 0x0Fu;
                if (type == 0xC0u) {
                    if (tr->cur < tr->end) pl->chan_prog[ch] = (*tr->cur++) & 0x7Fu;
                } else if (type == 0xD0u) {
                    if (tr->cur < tr->end) tr->cur++;
                } else {
                    if (tr->cur + 2 > tr->end) { tr->ended = true; break; }
                    uint8_t d1 = *tr->cur++;
                    uint8_t d2 = *tr->cur++;
                    if (type == 0x90u) midi_note_on(pl, ch, d1, d2);
                    else if (type == 0x80u) midi_note_on(pl, ch, d1, 0);
                }
            }

            if (!tr->ended) {
                if (tr->cur >= tr->end) tr->ended = true;
                else tr->delta_ticks = read_vlq(&tr->cur, tr->end);
            }
        }
    }

    if (!any_alive) {
        if (pl->loops_left < 0 || --pl->loops_left > 0) {
            midi_reset_playback(pl);
        } else {
            pl->state = MIDP_PLAYER_PREFETCHED;
        }
    }
}

void midp_audio_mix_s16(int16_t *out_samples, int32_t sample_count) {
    if (!out_samples || sample_count <= 0) return;
    if (!g_audio_enabled) {
        memset(out_samples, 0, (size_t)sample_count * sizeof(int16_t));
        return;
    }

    for (int32_t i = 0; i < sample_count; i++) {
        int32_t mix = 0;

        if (g_tone.active) {
            int32_t sq = (g_tone.phase & 0x80000000u) ? g_tone.amplitude : -g_tone.amplitude;
            mix += sq;
            g_tone.phase += g_tone.step;
            if (--g_tone.remaining_samples <= 0) g_tone.active = false;
        }

        for (int p = 0; p < MAX_PLAYERS; p++) {
            AudioPlayer *pl = &g_players[p];
            if (!pl->in_use || pl->state != MIDP_PLAYER_STARTED) continue;
            int32_t vol = pl->volume_0_100;
            if (vol <= 0) continue;

            if (pl->kind == MIDP_AUDIO_WAV && pl->pcm_samples && pl->pcm_frames > 0) {
                uint32_t idx = pl->pcm_pos_q12 >> 12;
                if (idx >= pl->pcm_frames) {
                    if (pl->loops_left < 0 || --pl->loops_left > 0) {
                        pl->pcm_pos_q12 = 0;
                        idx = 0;
                    } else {
                        pl->state = MIDP_PLAYER_PREFETCHED;
                        continue;
                    }
                }
                int32_t s = pl->pcm_samples[idx];
                mix += (s * vol) / 100;
                pl->pcm_pos_q12 += pl->pcm_step_q12;
            } else if (pl->kind == MIDP_AUDIO_MIDI && g_midi_enabled) {
                pl->tick_accum_q8 += 256u;
                while (pl->tick_accum_q8 >= pl->samples_per_tick_q8) {
                    pl->tick_accum_q8 -= pl->samples_per_tick_q8;
                    midi_step_tick(pl);
                    if (pl->state != MIDP_PLAYER_STARTED) break;
                }
                int32_t m_acc = 0;
                for (int v = 0; v < MAX_MIDI_VOICES; v++) {
                    MidiVoice *mv = &pl->voices[v];
                    if (!mv->active) continue;
                    int32_t wave;
                    if (mv->channel == 9u) {
                        uint32_t bit = ((g_noise_lfsr >> 0) ^ (g_noise_lfsr >> 2) ^
                                        (g_noise_lfsr >> 3) ^ (g_noise_lfsr >> 5)) & 1u;
                        g_noise_lfsr = (g_noise_lfsr >> 1) | (bit << 15);
                        wave = (g_noise_lfsr & 1u) ? 6144 : -6144;
                    } else {
                        /* Triangle + phase-aligned 25%-duty pulse blend (zero DC, full +/-6144 peak) */
                        uint32_t p12 = mv->phase >> 20; /* 0..4095 */
                        int32_t tri = (p12 < 2048u) ? ((int32_t)p12 * 6 - 6144) : (18432 - (int32_t)p12 * 6);
                        int32_t pulse = (p12 >= 1536u && p12 < 2560u) ? 6144 : -2048;
                        wave = ((tri + pulse) * 3) >> 2;
                    }
                    m_acc += (wave * mv->env_q12) >> 12;
                    mv->phase += mv->step;
                    if (mv->channel == 9u) {
                        if ((i & 7) == 0 && mv->env_q12 > 8) {
                            mv->env_q12 -= (mv->env_q12 >> 5) + 6;
                        }
                    } else if (mv->released) {
                        if ((i & 7) == 0 && mv->env_q12 > 8) {
                            mv->env_q12 -= (mv->env_q12 >> 5) + 12;
                        }
                    } else {
                        if ((i & 63) == 0 && mv->env_q12 > 8) {
                            mv->env_q12 -= (mv->env_q12 >> 8) + 1;
                        }
                    }
                    if (mv->env_q12 <= 8) mv->active = false;
                }
                mix += (m_acc * vol) / 100;
            }
        }

        if (mix > 32767) mix = 32767;
        if (mix < -32768) mix = -32768;
        out_samples[i] = (int16_t)mix;
    }
}

bool midp_audio_init(bool enable_audio, bool enable_midi) {
    memset(&g_tone, 0, sizeof(g_tone));
    memset(g_players, 0, sizeof(g_players));
    g_audio_enabled = enable_audio;
    g_midi_enabled = enable_midi;
    const char *la = getenv("MIDP_LOG_AUDIO");
    g_log_audio = (la && la[0] == '1');
    if (!enable_audio) return true;
    return midp_plat_audio_start(MIDP_AUDIO_SAMPLE_RATE, MIDP_AUDIO_BUFFER_LEN, midp_audio_mix_s16);
}

void midp_audio_shutdown(void) {
    midp_plat_audio_stop();
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (g_players[i].in_use) midp_audio_player_close(i + 1);
    }
}

bool midp_audio_play_tone(int32_t midi_note, int32_t duration_ms, int32_t volume_0_100) {
    if (!g_audio_enabled || duration_ms <= 0 || volume_0_100 <= 0) return true;
    if (midi_note < 0) midi_note = 0;
    if (midi_note > 127) midi_note = 127;
    if (volume_0_100 > 100) volume_0_100 = 100;

    midp_plat_audio_lock();
    g_tone.phase = 0;
    g_tone.step = g_note_step_q32[midi_note];
    g_tone.remaining_samples = (duration_ms * MIDP_AUDIO_SAMPLE_RATE) / 1000;
    g_tone.amplitude = (volume_0_100 * 6000) / 100;
    g_tone.active = (g_tone.remaining_samples > 0);
    midp_plat_audio_unlock();
    return true;
}

int32_t midp_audio_player_create(const uint8_t *data, int32_t len, const char *mime_type) {
    int slot = -1;
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (!g_players[i].in_use) { slot = i; break; }
    }
    if (slot < 0) return -1;

    AudioPlayer *pl = &g_players[slot];
    memset(pl, 0, sizeof(*pl));
    pl->in_use = true;
    pl->state = MIDP_PLAYER_UNREALIZED;
    pl->loop_count = 1;
    pl->loops_left = 1;
    pl->volume_0_100 = 80;
    pl->kind = MIDP_AUDIO_STUB;

    if (data && len >= 4) {
        if (memcmp(data, "RIFF", 4) == 0) {
            if (parse_wav(pl, data, len)) pl->kind = MIDP_AUDIO_WAV;
        } else if (memcmp(data, "MThd", 4) == 0) {
            if (parse_midi(pl, data, len)) pl->kind = MIDP_AUDIO_MIDI;
        } else if (len >= 7 && memcmp(data, "#!AMR\n", 6) == 0) {
            if (parse_amr(pl, data, len)) pl->kind = MIDP_AUDIO_WAV;
        }
    }
    if (pl->kind == MIDP_AUDIO_STUB && mime_type) {
        MIDP_LOG_ONCE("AUDIO", "Unsupported audio MIME/format, using safe stub player");
    }
    if (g_log_audio) {
        fprintf(stderr, "[AUDIO] create h=%d kind=%d len=%d mime=%s\n", slot + 1, (int)pl->kind, (int)len, mime_type ? mime_type : "(null)");
        fflush(stderr);
    }
    return slot + 1;
}

void midp_audio_player_realize(int32_t handle) {
    int idx = handle - 1;
    if (idx < 0 || idx >= MAX_PLAYERS || !g_players[idx].in_use) return;
    if (g_players[idx].state < MIDP_PLAYER_REALIZED) {
        g_players[idx].state = MIDP_PLAYER_REALIZED;
    }
}

void midp_audio_player_prefetch(int32_t handle) {
    int idx = handle - 1;
    if (idx < 0 || idx >= MAX_PLAYERS || !g_players[idx].in_use) return;
    if (g_players[idx].state < MIDP_PLAYER_PREFETCHED) {
        g_players[idx].state = MIDP_PLAYER_PREFETCHED;
    }
}

void midp_audio_player_start(int32_t handle) {
    int idx = handle - 1;
    if (idx < 0 || idx >= MAX_PLAYERS || !g_players[idx].in_use) return;
    AudioPlayer *pl = &g_players[idx];
    midp_plat_audio_lock();
    pl->loops_left = pl->loop_count;
    if (pl->kind == MIDP_AUDIO_WAV) pl->pcm_pos_q12 = 0;
    else if (pl->kind == MIDP_AUDIO_MIDI) midi_reset_playback(pl);
    pl->state = MIDP_PLAYER_STARTED;
    midp_plat_audio_unlock();
    if (g_log_audio) {
        fprintf(stderr, "[AUDIO] start h=%d kind=%d loop=%d vol=%d\n", handle, (int)pl->kind, (int)pl->loop_count, (int)pl->volume_0_100);
        fflush(stderr);
    }
}

void midp_audio_player_stop(int32_t handle) {
    int idx = handle - 1;
    if (idx < 0 || idx >= MAX_PLAYERS || !g_players[idx].in_use) return;
    bool was_started = false;
    midp_plat_audio_lock();
    if (g_players[idx].state == MIDP_PLAYER_STARTED) {
        g_players[idx].state = MIDP_PLAYER_PREFETCHED;
        was_started = true;
    }
    midp_plat_audio_unlock();
    if (g_log_audio && was_started) {
        fprintf(stderr, "[AUDIO] stop h=%d\n", handle);
        fflush(stderr);
    }
}

void midp_audio_player_close(int32_t handle) {
    int idx = handle - 1;
    if (idx < 0 || idx >= MAX_PLAYERS || !g_players[idx].in_use) return;
    midp_plat_audio_lock();
    int16_t *pcm = g_players[idx].pcm_samples;
    uint8_t *midi = g_players[idx].midi_buf;
    memset(&g_players[idx], 0, sizeof(g_players[idx]));
    midp_plat_audio_unlock();
    free(pcm);
    free(midi);
}

void midp_audio_player_set_loop_count(int32_t handle, int32_t count) {
    int idx = handle - 1;
    if (idx < 0 || idx >= MAX_PLAYERS || !g_players[idx].in_use) return;
    midp_plat_audio_lock();
    g_players[idx].loop_count = count;
    g_players[idx].loops_left = count;
    midp_plat_audio_unlock();
}

void midp_audio_player_set_volume(int32_t handle, int32_t level_0_100) {
    int idx = handle - 1;
    if (idx < 0 || idx >= MAX_PLAYERS || !g_players[idx].in_use) return;
    if (level_0_100 < 0) level_0_100 = 0;
    if (level_0_100 > 100) level_0_100 = 100;
    midp_plat_audio_lock();
    g_players[idx].volume_0_100 = level_0_100;
    midp_plat_audio_unlock();
}

int32_t midp_audio_player_get_state(int32_t handle) {
    int idx = handle - 1;
    if (idx < 0 || idx >= MAX_PLAYERS || !g_players[idx].in_use) return MIDP_PLAYER_CLOSED;
    return (int32_t)g_players[idx].state;
}
