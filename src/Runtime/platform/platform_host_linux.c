#if !defined(_WIN32)

#include "midp_platform.h"
#include "platform_host.h"
#include "../input/midp_input.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* SDL2 ABI constants & minimal definitions (zero build-time -dev header dependency) */
enum {
    HOST_SDL_INIT_AUDIO = 0x00000010u,
    HOST_SDL_INIT_VIDEO = 0x00000020u,
    HOST_SDL_WINDOWPOS_CENTERED = 0x2FFF0000u,
    HOST_SDL_WINDOW_SHOWN = 0x00000004u,
    HOST_SDL_WINDOW_RESIZABLE = 0x00000020u,
    HOST_SDL_RENDERER_ACCELERATED = 0x00000002u,
    HOST_SDL_TEXTUREACCESS_STREAMING = 1,
    HOST_SDL_PIXELFORMAT_RGB565 = 0x15151002u,
    HOST_SDL_QUIT = 0x100u,
    HOST_SDL_KEYDOWN = 0x300u,
    HOST_SDL_KEYUP = 0x301u,
    HOST_AUDIO_S16LSB = 0x8010u
};

typedef struct {
    int x, y, w, h;
} HostSdlRect;

typedef struct {
    uint32_t type;
    uint32_t timestamp;
    uint32_t windowID;
    uint8_t state;
    uint8_t repeat;
    uint8_t padding2;
    uint8_t padding3;
    int32_t scancode;
    int32_t sym;
    uint16_t mod;
    uint32_t unused;
} HostSdlKeyboardEvent;

typedef union {
    uint32_t type;
    HostSdlKeyboardEvent key;
    uint8_t pad[128];
} HostSdlEvent;

typedef void (*HostSdlAudioCallback)(void *userdata, uint8_t *stream, int len);

typedef struct {
    int freq;
    uint16_t format;
    uint8_t channels;
    uint8_t silence;
    uint16_t samples;
    uint16_t padding;
    uint32_t size;
    HostSdlAudioCallback callback;
    void *userdata;
} HostSdlAudioSpec;

typedef struct {
    void *lib;
    int (*Init)(uint32_t flags);
    void (*Quit)(void);
    const char *(*GetError)(void);
    void *(*CreateWindow)(const char *title, int x, int y, int w, int h, uint32_t flags);
    void (*DestroyWindow)(void *window);
    void *(*CreateRenderer)(void *window, int index, uint32_t flags);
    void (*DestroyRenderer)(void *renderer);
    int (*RenderSetLogicalSize)(void *renderer, int w, int h);
    void *(*CreateTexture)(void *renderer, uint32_t format, int access, int w, int h);
    void (*DestroyTexture)(void *texture);
    int (*UpdateTexture)(void *texture, const HostSdlRect *rect, const void *pixels, int pitch);
    int (*RenderClear)(void *renderer);
    int (*RenderCopy)(void *renderer, void *texture, const HostSdlRect *srcrect, const HostSdlRect *dstrect);
    void (*RenderPresent)(void *renderer);
    int (*PollEvent)(HostSdlEvent *event);
    uint32_t (*OpenAudioDevice)(const char *dev, int iscapture, const HostSdlAudioSpec *desired, HostSdlAudioSpec *obtained, int allowed);
    void (*CloseAudioDevice)(uint32_t dev);
    void (*PauseAudioDevice)(uint32_t dev, int pause_on);
    void (*LockAudioDevice)(uint32_t dev);
    void (*UnlockAudioDevice)(uint32_t dev);
} HostSdl2Api;

static HostSdl2Api g_sdl;
static void *g_win = NULL;
static void *g_ren = NULL;
static void *g_tex = NULL;
static int32_t g_hw_w = 320;
static int32_t g_hw_h = 240;
static bool g_headless = false;
static bool g_closed = false;
static uint32_t g_audio_dev = 0;
static MidpAudioCallback g_audio_cb = NULL;
static struct timespec g_start_ts;
static bool g_ts_init = false;

static bool load_sym(void *lib, void *fn_ptr, const char *name) {
    void *sym = dlsym(lib, name);
    if (!sym) return false;
    memcpy(fn_ptr, &sym, sizeof(sym));
    return true;
}

static bool load_sdl2_runtime(void) {
    memset(&g_sdl, 0, sizeof(g_sdl));
    g_sdl.lib = dlopen("libSDL2-2.0.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!g_sdl.lib) g_sdl.lib = dlopen("libSDL2.so", RTLD_LAZY | RTLD_LOCAL);
    if (!g_sdl.lib) {
        fprintf(stderr,
            "[host-linux] Failed to load libSDL2-2.0.so.0 (%s).\n"
            "[host-linux] Install runtime SDL2 (e.g. `sudo apt install libsdl2-2.0-0`), or run with MIDP_HEADLESS=1.\n",
            dlerror() ? dlerror() : "unknown");
        return false;
    }

    bool ok = true;
    ok &= load_sym(g_sdl.lib, &g_sdl.Init, "SDL_Init");
    ok &= load_sym(g_sdl.lib, &g_sdl.Quit, "SDL_Quit");
    ok &= load_sym(g_sdl.lib, &g_sdl.GetError, "SDL_GetError");
    ok &= load_sym(g_sdl.lib, &g_sdl.CreateWindow, "SDL_CreateWindow");
    ok &= load_sym(g_sdl.lib, &g_sdl.DestroyWindow, "SDL_DestroyWindow");
    ok &= load_sym(g_sdl.lib, &g_sdl.CreateRenderer, "SDL_CreateRenderer");
    ok &= load_sym(g_sdl.lib, &g_sdl.DestroyRenderer, "SDL_DestroyRenderer");
    ok &= load_sym(g_sdl.lib, &g_sdl.RenderSetLogicalSize, "SDL_RenderSetLogicalSize");
    ok &= load_sym(g_sdl.lib, &g_sdl.CreateTexture, "SDL_CreateTexture");
    ok &= load_sym(g_sdl.lib, &g_sdl.DestroyTexture, "SDL_DestroyTexture");
    ok &= load_sym(g_sdl.lib, &g_sdl.UpdateTexture, "SDL_UpdateTexture");
    ok &= load_sym(g_sdl.lib, &g_sdl.RenderClear, "SDL_RenderClear");
    ok &= load_sym(g_sdl.lib, &g_sdl.RenderCopy, "SDL_RenderCopy");
    ok &= load_sym(g_sdl.lib, &g_sdl.RenderPresent, "SDL_RenderPresent");
    ok &= load_sym(g_sdl.lib, &g_sdl.PollEvent, "SDL_PollEvent");
    ok &= load_sym(g_sdl.lib, &g_sdl.OpenAudioDevice, "SDL_OpenAudioDevice");
    ok &= load_sym(g_sdl.lib, &g_sdl.CloseAudioDevice, "SDL_CloseAudioDevice");
    ok &= load_sym(g_sdl.lib, &g_sdl.PauseAudioDevice, "SDL_PauseAudioDevice");
    ok &= load_sym(g_sdl.lib, &g_sdl.LockAudioDevice, "SDL_LockAudioDevice");
    ok &= load_sym(g_sdl.lib, &g_sdl.UnlockAudioDevice, "SDL_UnlockAudioDevice");
    if (!ok) {
        fprintf(stderr, "[host-linux] Missing expected SDL2 symbols in libSDL2.\n");
        dlclose(g_sdl.lib);
        g_sdl.lib = NULL;
        return false;
    }
    return true;
}

static bool map_scancode_to_btn(int32_t sc, MidpPhysicalButton *out_btn) {
    switch (sc) {
        case 82: *out_btn = MIDP_BTN_UP;     return true; /* SDL_SCANCODE_UP */
        case 81: *out_btn = MIDP_BTN_DOWN;   return true; /* SDL_SCANCODE_DOWN */
        case 80: *out_btn = MIDP_BTN_LEFT;   return true; /* SDL_SCANCODE_LEFT */
        case 79: *out_btn = MIDP_BTN_RIGHT;  return true; /* SDL_SCANCODE_RIGHT */
        case 40: *out_btn = MIDP_BTN_START;  return true; /* SDL_SCANCODE_RETURN */
        case 41: *out_btn = MIDP_BTN_SELECT; return true; /* SDL_SCANCODE_ESCAPE */
        case 29: *out_btn = MIDP_BTN_A;      return true; /* Z */
        case 27: *out_btn = MIDP_BTN_B;      return true; /* X */
        case 6:  *out_btn = MIDP_BTN_X;      return true; /* C */
        case 25: *out_btn = MIDP_BTN_Y;      return true; /* V */
        case 4:  *out_btn = MIDP_BTN_L1;     return true; /* A */
        case 22: *out_btn = MIDP_BTN_R1;     return true; /* S */
        case 20: *out_btn = MIDP_BTN_L2;     return true; /* Q */
        case 26: *out_btn = MIDP_BTN_R2;     return true; /* W */
        default: return false;
    }
}

bool midp_plat_init(const char *window_title, int32_t hw_w, int32_t hw_h, bool headless) {
    g_hw_w = hw_w > 0 ? hw_w : 320;
    g_hw_h = hw_h > 0 ? hw_h : 240;
    g_headless = headless;
    g_closed = false;

    clock_gettime(CLOCK_MONOTONIC, &g_start_ts);
    g_ts_init = true;

    if (headless) return true;
    if (!load_sdl2_runtime()) return false;

    if (g_sdl.Init(HOST_SDL_INIT_VIDEO | HOST_SDL_INIT_AUDIO) < 0) {
        if (g_sdl.Init(HOST_SDL_INIT_VIDEO) < 0) {
            fprintf(stderr, "[host-linux] SDL_Init failed: %s\n", g_sdl.GetError());
            return false;
        }
    }

    g_win = g_sdl.CreateWindow(
        window_title ? window_title : "jar2pocketgo [host]",
        (int)HOST_SDL_WINDOWPOS_CENTERED,
        (int)HOST_SDL_WINDOWPOS_CENTERED,
        g_hw_w * MIDP_HOST_WINDOW_SCALE,
        g_hw_h * MIDP_HOST_WINDOW_SCALE,
        HOST_SDL_WINDOW_SHOWN | HOST_SDL_WINDOW_RESIZABLE);
    if (!g_win) {
        fprintf(stderr, "[host-linux] SDL_CreateWindow failed: %s\n", g_sdl.GetError());
        return false;
    }

    g_ren = g_sdl.CreateRenderer(g_win, -1, HOST_SDL_RENDERER_ACCELERATED);
    if (!g_ren) g_ren = g_sdl.CreateRenderer(g_win, -1, 0);
    if (!g_ren) {
        fprintf(stderr, "[host-linux] SDL_CreateRenderer failed: %s\n", g_sdl.GetError());
        return false;
    }
    g_sdl.RenderSetLogicalSize(g_ren, g_hw_w, g_hw_h);

    g_tex = g_sdl.CreateTexture(
        g_ren, HOST_SDL_PIXELFORMAT_RGB565,
        HOST_SDL_TEXTUREACCESS_STREAMING, g_hw_w, g_hw_h);
    if (!g_tex) {
        fprintf(stderr, "[host-linux] SDL_CreateTexture failed: %s\n", g_sdl.GetError());
        return false;
    }
    return true;
}

void midp_plat_shutdown(void) {
    midp_plat_audio_stop();
    if (!g_headless && g_sdl.lib) {
        if (g_tex) { g_sdl.DestroyTexture(g_tex); g_tex = NULL; }
        if (g_ren) { g_sdl.DestroyRenderer(g_ren); g_ren = NULL; }
        if (g_win) { g_sdl.DestroyWindow(g_win); g_win = NULL; }
        if (g_sdl.Quit) g_sdl.Quit();
        dlclose(g_sdl.lib);
        g_sdl.lib = NULL;
    }
}

void midp_plat_blit_rgb565(const uint16_t *pixels, int32_t width, int32_t height) {
    if (g_headless || !g_tex || !g_ren || !pixels || width <= 0 || height <= 0) return;
    int32_t cw = (width < g_hw_w) ? width : g_hw_w;
    int32_t ch = (height < g_hw_h) ? height : g_hw_h;
    HostSdlRect r = { 0, 0, cw, ch };
    g_sdl.UpdateTexture(g_tex, &r, pixels, width * (int32_t)sizeof(uint16_t));
    g_sdl.RenderClear(g_ren);
    g_sdl.RenderCopy(g_ren, g_tex, NULL, NULL);
    g_sdl.RenderPresent(g_ren);
}

uint16_t *midp_plat_lock_fb(int32_t *out_pitch_pixels) {
    (void)out_pitch_pixels;
    return NULL;
}

void midp_plat_unlock_and_flip(void) {
}

bool midp_plat_poll_events(bool rotate90_active) {
    if (g_headless || !g_sdl.PollEvent) return !g_closed;
    HostSdlEvent ev;
    while (g_sdl.PollEvent(&ev)) {
        if (ev.type == HOST_SDL_QUIT) {
            g_closed = true;
        } else if (ev.type == HOST_SDL_KEYDOWN || ev.type == HOST_SDL_KEYUP) {
            if (ev.type == HOST_SDL_KEYDOWN && ev.key.repeat != 0) continue;
            MidpPhysicalButton btn;
            if (map_scancode_to_btn(ev.key.scancode, &btn)) {
                midp_input_on_physical_button(btn, ev.type == HOST_SDL_KEYDOWN, rotate90_active);
            }
        }
    }
    return !g_closed;
}

uint32_t midp_plat_ticks_ms(void) {
    if (!g_ts_init) {
        clock_gettime(CLOCK_MONOTONIC, &g_start_ts);
        g_ts_init = true;
        return 0;
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int64_t sec = (int64_t)(now.tv_sec - g_start_ts.tv_sec);
    int64_t nsec = (int64_t)(now.tv_nsec - g_start_ts.tv_nsec);
    return (uint32_t)(sec * 1000LL + nsec / 1000000LL);
}

void midp_plat_sleep_ms(uint32_t ms) {
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000u);
    req.tv_nsec = (long)((ms % 1000u) * 1000000u);
    nanosleep(&req, NULL);
}

static void host_sdl_audio_trampoline(void *userdata, uint8_t *stream, int len) {
    (void)userdata;
    if (g_audio_cb && stream && len > 0) {
        g_audio_cb((int16_t *)stream, (int32_t)(len / 2));
    } else if (stream && len > 0) {
        memset(stream, 0, (size_t)len);
    }
}

bool midp_plat_audio_start(int32_t sample_rate, int32_t buffer_samples, MidpAudioCallback cb) {
    if (g_headless || !cb || !g_sdl.OpenAudioDevice) return true;
    g_audio_cb = cb;

    HostSdlAudioSpec want, have;
    memset(&want, 0, sizeof(want));
    want.freq = sample_rate;
    want.format = HOST_AUDIO_S16LSB;
    want.channels = 1;
    want.samples = (uint16_t)buffer_samples;
    want.callback = host_sdl_audio_trampoline;

    g_audio_dev = g_sdl.OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (g_audio_dev == 0) return false;
    g_sdl.PauseAudioDevice(g_audio_dev, 0);
    return true;
}

void midp_plat_audio_stop(void) {
    if (g_audio_dev != 0 && g_sdl.CloseAudioDevice) {
        g_sdl.PauseAudioDevice(g_audio_dev, 1);
        g_sdl.CloseAudioDevice(g_audio_dev);
        g_audio_dev = 0;
    }
    g_audio_cb = NULL;
}

void midp_plat_audio_lock(void) {
    if (g_audio_dev != 0 && g_sdl.LockAudioDevice) g_sdl.LockAudioDevice(g_audio_dev);
}

void midp_plat_audio_unlock(void) {
    if (g_audio_dev != 0 && g_sdl.UnlockAudioDevice) g_sdl.UnlockAudioDevice(g_audio_dev);
}

int midp_plat_fsync_fd(int fd) {
    return fsync(fd);
}

#endif /* !_WIN32 */
