#include "midp_platform.h"
#include "platform_miyoo.h"
#include "../core/midp_core.h"
#include "../input/midp_input.h"

#ifndef _WIN32

#include <SDL/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if defined(__linux__)
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#endif

static SDL_Surface *g_screen = NULL;
static int32_t g_hw_w = 320;
static int32_t g_hw_h = 240;
static bool g_headless = false;
static bool g_audio_open = false;
static MidpAudioCallback g_audio_cb = NULL;

#if defined(__linux__)
static int g_fb_fd = -1;
static uint8_t *g_fb_map = NULL;
static size_t g_fb_len = 0;
static uint16_t *g_fb_pixels = NULL;
static bool g_fb_atexit_reg = false;

static void fb_direct_shutdown(void) {
    if (g_fb_map != NULL) {
        munmap(g_fb_map, g_fb_len);
        g_fb_map = NULL;
        g_fb_len = 0;
        g_fb_pixels = NULL;
    }
    if (g_fb_fd >= 0) {
        close(g_fb_fd);
        g_fb_fd = -1;
    }
}

static void miyoo_reset_vt(void) {
    /* Reset Linux VT / keyboard mode before SDL_Init so an earlier abnormal
     * exit (SIGABRT/SIGKILL) never leaves tty locked in KD_GRAPHICS / K_RAW. */
    int tty = open("/dev/tty0", O_RDWR);
    if (tty < 0) tty = open("/dev/tty", O_RDWR);
    if (tty >= 0) {
        (void)ioctl(tty, VT_UNLOCKSWITCH, 1);
        (void)ioctl(tty, KDSETMODE, KD_TEXT);
        (void)ioctl(tty, KDSKBMODE, K_XLATE);
        close(tty);
    }
}

static bool fb_direct_init(void) {
    if (g_fb_pixels != NULL) return true;
    const char *disable_env = getenv("MIDP_NO_DIRECT_FB");
    if (disable_env && disable_env[0] == '1') {
        fprintf(stderr, "[jar2pocketgo:FB] direct /dev/fb0 disabled by MIDP_NO_DIRECT_FB=1\n");
        return false;
    }

    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) return false;

    struct fb_fix_screeninfo finfo;
    struct fb_var_screeninfo vinfo;
    memset(&finfo, 0, sizeof(finfo));
    memset(&vinfo, 0, sizeof(vinfo));
    if (ioctl(fd, FBIOGET_FSCREENINFO, &finfo) != 0 ||
        ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) != 0) {
        close(fd);
        return false;
    }

    size_t row_bytes = (size_t)g_hw_w * 2u;
    size_t offset = (size_t)vinfo.yoffset * (size_t)finfo.line_length +
                    (size_t)vinfo.xoffset * 2u;
    size_t frame_bytes = (size_t)g_hw_h * (size_t)finfo.line_length;
    if (vinfo.xres != (uint32_t)g_hw_w || vinfo.yres != (uint32_t)g_hw_h ||
        vinfo.bits_per_pixel != 16u || finfo.line_length != (uint32_t)row_bytes ||
        (offset & 3u) != 0u ||
        offset + frame_bytes > (size_t)finfo.smem_len) {
        close(fd);
        return false;
    }

    void *map = mmap(NULL, (size_t)finfo.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        close(fd);
        return false;
    }

    g_fb_fd = fd;
    g_fb_map = (uint8_t *)map;
    g_fb_len = (size_t)finfo.smem_len;
    g_fb_pixels = (uint16_t *)(g_fb_map + offset);
    if (!g_fb_atexit_reg) {
        atexit(fb_direct_shutdown);
        g_fb_atexit_reg = true;
    }
    fprintf(stderr, "[jar2pocketgo:FB] direct /dev/fb0 active (%ux%u@16bpp stride=%u yoff=%u)\n",
            (unsigned)vinfo.xres, (unsigned)vinfo.yres,
            (unsigned)finfo.line_length, (unsigned)vinfo.yoffset);
    return true;
}
#endif

static bool map_sdl_key(SDLKey sym, MidpPhysicalButton *out_btn) {
    switch (sym) {
        case MIYOO_KEY_UP:     *out_btn = MIDP_BTN_UP;     return true;
        case MIYOO_KEY_DOWN:   *out_btn = MIDP_BTN_DOWN;   return true;
        case MIYOO_KEY_LEFT:   *out_btn = MIDP_BTN_LEFT;   return true;
        case MIYOO_KEY_RIGHT:  *out_btn = MIDP_BTN_RIGHT;  return true;
        case MIYOO_KEY_A:      *out_btn = MIDP_BTN_A;      return true;
        case MIYOO_KEY_B:      *out_btn = MIDP_BTN_B;      return true;
        case MIYOO_KEY_X:      *out_btn = MIDP_BTN_X;      return true;
        case MIYOO_KEY_Y:      *out_btn = MIDP_BTN_Y;      return true;
        case MIYOO_KEY_L1:     *out_btn = MIDP_BTN_L1;     return true;
        case MIYOO_KEY_R1:     *out_btn = MIDP_BTN_R1;     return true;
        case MIYOO_KEY_L2:     *out_btn = MIDP_BTN_L2;     return true;
        case MIYOO_KEY_R2:     *out_btn = MIDP_BTN_R2;     return true;
        case MIYOO_KEY_START:  *out_btn = MIDP_BTN_START;  return true;
        case MIYOO_KEY_SELECT: *out_btn = MIDP_BTN_SELECT; return true;
        default: return false;
    }
}

bool midp_plat_init(const char *window_title, int32_t hw_w, int32_t hw_h, bool headless) {
    g_hw_w = hw_w > 0 ? hw_w : 320;
    g_hw_h = hw_h > 0 ? hw_h : 240;
    g_headless = headless;
    if (headless) return true;

#if defined(__linux__)
    miyoo_reset_vt();
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0) {
        midp_diag_log("SDL", SDL_GetError());
        if (SDL_Init(SDL_INIT_VIDEO) < 0) {
            midp_diag_log("SDL_ERR", SDL_GetError());
            return false;
        }
    }
    SDL_ShowCursor(SDL_DISABLE);
    if (window_title) SDL_WM_SetCaption(window_title, NULL);

    g_screen = SDL_SetVideoMode(hw_w, hw_h, 16, SDL_SWSURFACE);
    if (!g_screen) {
        g_screen = SDL_SetVideoMode(hw_w, hw_h, 16, SDL_HWSURFACE | SDL_DOUBLEBUF);
    }
    if (!g_screen) {
        midp_diag_log("SDL_VID", SDL_GetError());
        return false;
    }
#if defined(__linux__)
    (void)fb_direct_init();
#endif
    return true;
}

void midp_plat_shutdown(void) {
    midp_plat_audio_stop();
#if defined(__linux__)
    fb_direct_shutdown();
#endif
    if (!g_headless) {
        SDL_Quit();
    }
    g_screen = NULL;
}

void midp_plat_blit_rgb565(const uint16_t *pixels, int32_t width, int32_t height) {
    if (g_headless || !pixels) return;
#if defined(__linux__)
    if (g_fb_pixels != NULL) {
        int32_t copy_w = (width < g_hw_w) ? width : g_hw_w;
        int32_t copy_h = (height < g_hw_h) ? height : g_hw_h;
        if (copy_w == width && copy_w == g_hw_w) {
            memcpy(g_fb_pixels, pixels, (size_t)copy_h * (size_t)g_hw_w * sizeof(uint16_t));
        } else {
            for (int32_t y = 0; y < copy_h; y++) {
                memcpy(g_fb_pixels + (size_t)y * (size_t)g_hw_w,
                       pixels + (size_t)y * (size_t)width,
                       (size_t)copy_w * sizeof(uint16_t));
            }
        }
        return;
    }
#endif
    if (!g_screen) return;
    if (SDL_MUSTLOCK(g_screen)) {
        if (SDL_LockSurface(g_screen) < 0) return;
    }
    int32_t copy_w = (width < g_screen->w) ? width : g_screen->w;
    int32_t copy_h = (height < g_screen->h) ? height : g_screen->h;
    uint8_t *dst_base = (uint8_t *)g_screen->pixels;
    if (copy_w == width && (int32_t)g_screen->pitch == copy_w * 2) {
        memcpy(dst_base, pixels, (size_t)copy_h * (size_t)g_screen->pitch);
    } else {
        for (int32_t y = 0; y < copy_h; y++) {
            memcpy(dst_base + (size_t)y * (size_t)g_screen->pitch,
                   pixels + (size_t)y * (size_t)width,
                   (size_t)copy_w * sizeof(uint16_t));
        }
    }
    if (SDL_MUSTLOCK(g_screen)) {
        SDL_UnlockSurface(g_screen);
    }
    SDL_Flip(g_screen);
}

uint16_t *midp_plat_lock_fb(int32_t *out_pitch_pixels) {
    if (g_headless) return NULL;
#if defined(__linux__)
    if (g_fb_pixels != NULL) {
        if (out_pitch_pixels) *out_pitch_pixels = g_hw_w;
        return g_fb_pixels;
    }
#endif
    if (!g_screen || !g_screen->format ||
        g_screen->w != g_hw_w || g_screen->h != g_hw_h ||
        g_screen->format->BitsPerPixel != 16 || (g_screen->pitch & 3) != 0) {
        return NULL;
    }
    if (SDL_MUSTLOCK(g_screen)) {
        if (SDL_LockSurface(g_screen) < 0) return NULL;
    }
    if (out_pitch_pixels) *out_pitch_pixels = (int32_t)(g_screen->pitch >> 1);
    return (uint16_t *)g_screen->pixels;
}

void midp_plat_unlock_and_flip(void) {
    if (g_headless) return;
#if defined(__linux__)
    if (g_fb_pixels != NULL) {
        return;
    }
#endif
    if (!g_screen) return;
    if (SDL_MUSTLOCK(g_screen)) {
        SDL_UnlockSurface(g_screen);
    }
    SDL_Flip(g_screen);
}

bool midp_plat_poll_events(bool rotate90_active) {
    if (g_headless) return true;
    SDL_Event evt;
    while (SDL_PollEvent(&evt)) {
        if (evt.type == SDL_QUIT) return false;
        if (evt.type == SDL_KEYDOWN || evt.type == SDL_KEYUP) {
            if (evt.type == SDL_KEYDOWN && evt.key.keysym.sym == MIYOO_KEY_RESET) {
                return false;
            }
            MidpPhysicalButton btn;
            if (map_sdl_key(evt.key.keysym.sym, &btn)) {
                midp_input_on_physical_button(btn, evt.type == SDL_KEYDOWN, rotate90_active);
            }
        }
    }
    return true;
}

uint32_t midp_plat_ticks_ms(void) {
    return (uint32_t)SDL_GetTicks();
}

void midp_plat_sleep_ms(uint32_t ms) {
    SDL_Delay(ms);
}

static void sdl_audio_trampoline(void *userdata, Uint8 *stream, int len) {
    (void)userdata;
    if (g_audio_cb && len > 0) {
        g_audio_cb((int16_t *)stream, len / 2);
    }
}

bool midp_plat_audio_start(int32_t sample_rate, int32_t buffer_samples, MidpAudioCallback cb) {
    if (g_headless || !cb) return true;
    g_audio_cb = cb;
    SDL_AudioSpec want;
    memset(&want, 0, sizeof(want));
    want.freq = sample_rate;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = (Uint16)buffer_samples;
    want.callback = sdl_audio_trampoline;
    /* Pass NULL as obtained so SDL 1.2 transparently converts rate/channels if needed */
    if (SDL_OpenAudio(&want, NULL) < 0) return false;
    g_audio_open = true;
    SDL_PauseAudio(0);
    return true;
}

void midp_plat_audio_stop(void) {
    if (g_audio_open) {
        SDL_CloseAudio();
        g_audio_open = false;
    }
}

void midp_plat_audio_lock(void) {
    if (g_audio_open) SDL_LockAudio();
}

void midp_plat_audio_unlock(void) {
    if (g_audio_open) SDL_UnlockAudio();
}

int midp_plat_fsync_fd(int fd) {
    return fsync(fd);
}

#endif /* !_WIN32 */
