#include "midp_core.h"
#include "../gfx/midp_gfx.h"
#include "../input/midp_input.h"
#include "../storage/midp_storage.h"
#include "../audio/midp_audio.h"
#include "../platform/midp_platform.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <signal.h>
#if defined(__arm__)
#include <ucontext.h>
#endif
#include <unistd.h>
#endif

static MidpRuntimeConfig g_cfg;
static char g_resolved_base_dir[512] = ".";
static FILE *g_diag_log = NULL;
static volatile uint32_t g_frame_count = 0;

#ifndef _WIN32
static void write_hex32(int fd, uint32_t v) {
    static const char hex[] = "0123456789abcdef";
    char buf[10];
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 8; i++) {
        buf[2 + i] = hex[(v >> (28 - i * 4)) & 0xFu];
    }
    ssize_t unused = write(fd, buf, 10);
    (void)unused;
}

static void write_str(int fd, const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    ssize_t unused = write(fd, s, n);
    (void)unused;
}

static void crash_signal_handler(int sig, siginfo_t *info, void *uctx) {
    int fd = STDERR_FILENO;
    write_str(fd, "\n[CRASH] sig=");
    write_hex32(fd, (uint32_t)sig);
    write_str(fd, " frame=");
    write_hex32(fd, g_frame_count);
    if (info) {
        write_str(fd, " addr=");
        write_hex32(fd, (uint32_t)(uintptr_t)info->si_addr);
    }
#if defined(__arm__)
    if (uctx) {
        const ucontext_t *uc = (const ucontext_t *)uctx;
        write_str(fd, " pc=");
        write_hex32(fd, (uint32_t)uc->uc_mcontext.arm_pc);
        write_str(fd, " lr=");
        write_hex32(fd, (uint32_t)uc->uc_mcontext.arm_lr);
        write_str(fd, " sp=");
        write_hex32(fd, (uint32_t)uc->uc_mcontext.arm_sp);
    }
#else
    (void)uctx;
#endif
    write_str(fd, "\n");
    fsync(fd);
    _exit(128 + sig);
}

static void install_crash_handlers(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = crash_signal_handler;
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGILL,  &sa, NULL);
    sigaction(SIGBUS,  &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGFPE,  &sa, NULL);
}
#endif
static volatile bool g_quit_requested = false;
static uint32_t g_fps_x10 = 0;
static uint32_t g_fps_window_start_ms = 0;
static uint32_t g_fps_window_frames = 0;

static uint32_t g_java_heap_used = 0;
static uint32_t g_java_heap_max = 0;
static uint32_t g_active_threads = 1;

static uint8_t g_profile_enabled = 0;
static uint32_t g_prof_win_start_ms = 0;
static uint32_t g_prof_win_frames = 0;
static uint32_t g_prof_3d_ms = 0;
static uint32_t g_prof_3d_calls = 0;
static uint32_t g_prof_3d_tris = 0;
static uint32_t g_prof_draw_rgb_ms = 0;
static uint32_t g_prof_present_ms = 0;
static uint32_t g_prof_blit_ms = 0;
static uint32_t g_prof_gc_ms = 0;
static uint32_t g_prof_gc_count = 0;
static uint32_t g_prof_gc_full = 0;

/* Provided by midp_image.c */
extern void midp_image_get_pool_stats(uint32_t *out_bytes, uint32_t *out_count);

/* Optional headless automation controls */
static uint32_t g_headless_max_frames = 0;
static const char *g_headless_dump_bmp = NULL;
static const char *g_headless_snap_prefix = NULL;

typedef struct {
    uint32_t press_frame;
    uint32_t release_frame;
    MidpPhysicalButton btn;
} HeadlessKeyStep;

#define MAX_HEADLESS_STEPS 32
static HeadlessKeyStep g_headless_keys[MAX_HEADLESS_STEPS];
static int32_t g_headless_key_count = 0;
static uint32_t g_headless_snaps[MAX_HEADLESS_STEPS];
static int32_t g_headless_snap_count = 0;

static bool parse_headless_btn(const char *s, MidpPhysicalButton *out) {
    static const struct { const char *name; MidpPhysicalButton btn; } tbl[] = {
        { "UP", MIDP_BTN_UP }, { "DOWN", MIDP_BTN_DOWN },
        { "LEFT", MIDP_BTN_LEFT }, { "RIGHT", MIDP_BTN_RIGHT },
        { "A", MIDP_BTN_A }, { "B", MIDP_BTN_B },
        { "X", MIDP_BTN_X }, { "Y", MIDP_BTN_Y },
        { "L1", MIDP_BTN_L1 }, { "R1", MIDP_BTN_R1 },
        { "L2", MIDP_BTN_L2 }, { "R2", MIDP_BTN_R2 },
        { "START", MIDP_BTN_START }, { "SELECT", MIDP_BTN_SELECT }
    };
    for (size_t i = 0; i < sizeof(tbl) / sizeof(tbl[0]); i++) {
        if (strcmp(s, tbl[i].name) == 0) {
            *out = tbl[i].btn;
            return true;
        }
    }
    return false;
}

static void init_headless_scripts(void) {
    g_headless_key_count = 0;
    g_headless_snap_count = 0;
    const char *keys_env = getenv("MIDP_HEADLESS_KEYS");
    if (keys_env && keys_env[0] != '\0') {
        char buf[512];
        snprintf(buf, sizeof(buf), "%s", keys_env);
        char *p = buf;
        while (p && *p && g_headless_key_count < MAX_HEADLESS_STEPS) {
            char *comma = strchr(p, ',');
            if (comma) *comma = '\0';
            char *colon = strchr(p, ':');
            if (colon) {
                *colon = '\0';
                uint32_t f = (uint32_t)strtoul(p, NULL, 10);
                char *bname = colon + 1;
                uint32_t dur = 4u;
                char *colon2 = strchr(bname, ':');
                if (colon2) {
                    *colon2 = '\0';
                    uint32_t d = (uint32_t)strtoul(colon2 + 1, NULL, 10);
                    if (d > 0) dur = d;
                }
                MidpPhysicalButton btn;
                if (f > 0 && parse_headless_btn(bname, &btn)) {
                    g_headless_keys[g_headless_key_count].press_frame = f;
                    g_headless_keys[g_headless_key_count].release_frame = f + dur;
                    g_headless_keys[g_headless_key_count].btn = btn;
                    g_headless_key_count++;
                }
            }
            p = comma ? (comma + 1) : NULL;
        }
    }
    g_headless_snap_prefix = getenv("MIDP_HEADLESS_SNAP_PREFIX");
    const char *snaps_env = getenv("MIDP_HEADLESS_SNAPS");
    if (g_headless_snap_prefix && snaps_env && snaps_env[0] != '\0') {
        char buf[512];
        snprintf(buf, sizeof(buf), "%s", snaps_env);
        char *p = buf;
        while (p && *p && g_headless_snap_count < MAX_HEADLESS_STEPS) {
            char *comma = strchr(p, ',');
            if (comma) *comma = '\0';
            uint32_t f = (uint32_t)strtoul(p, NULL, 10);
            if (f > 0) g_headless_snaps[g_headless_snap_count++] = f;
            p = comma ? (comma + 1) : NULL;
        }
    }
}

static void step_headless_scripts(bool rotate90) {
    if (!g_cfg.headless) return;
    for (int32_t i = 0; i < g_headless_key_count; i++) {
        if (g_frame_count == g_headless_keys[i].press_frame) {
            midp_input_on_physical_button(g_headless_keys[i].btn, true, rotate90);
        } else if (g_frame_count == g_headless_keys[i].release_frame) {
            midp_input_on_physical_button(g_headless_keys[i].btn, false, rotate90);
        }
    }
    for (int32_t i = 0; i < g_headless_snap_count; i++) {
        if (g_frame_count == g_headless_snaps[i] && g_headless_snap_prefix &&
            strlen(g_headless_snap_prefix) < 512) {
            char path[600];
            snprintf(path, sizeof(path), "%s_%u.bmp",
                     g_headless_snap_prefix, (unsigned)g_frame_count);
            midp_gfx_dump_bmp(path);
        }
    }
}

void midp_diag_log(const char *category, const char *detail) {
    fprintf(stderr, "[jar2pocketgo:%s] %s\n",
            category ? category : "INFO",
            detail ? detail : "");
    fflush(stderr);
    if (g_diag_log) {
        fprintf(g_diag_log, "[%s] %s\n",
                category ? category : "INFO",
                detail ? detail : "");
        fflush(g_diag_log);
    }
}

void midp_log_once_msg(uint8_t *seen_flag, const char *category, const char *detail) {
    if (seen_flag) {
        *seen_flag = 1;
    }
    midp_diag_log(category ? category : "WARN", detail);
}

static void trim_ws(char *s) {
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                       s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
    char *p = s;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (p != s) {
        memmove(s, p, strlen(p) + 1);
    }
}

static bool parse_bool_val(const char *v) {
    return strcmp(v, "1") == 0 || strcmp(v, "on") == 0 ||
           strcmp(v, "true") == 0 || strcmp(v, "yes") == 0;
}

static void apply_cfg_line(const char *key, const char *val,
                           MidpRuntimeConfig *cfg) {
    if (strcmp(key, "width") == 0) {
        int v = atoi(val);
        if (v >= 64 && v <= 640) cfg->virtual_width = v;
    } else if (strcmp(key, "height") == 0) {
        int v = atoi(val);
        if (v >= 64 && v <= 640) cfg->virtual_height = v;
    } else if (strcmp(key, "scale") == 0) {
        if (strcmp(val, "fit") == 0) cfg->scale_mode = MIDP_SCALE_FIT;
        else if (strcmp(val, "center") == 0) cfg->scale_mode = MIDP_SCALE_CENTER;
        else if (strcmp(val, "rotate90") == 0) cfg->scale_mode = MIDP_SCALE_ROTATE90;
        else if (strcmp(val, "stretch") == 0) cfg->scale_mode = MIDP_SCALE_STRETCH;
    } else if (strcmp(key, "softkeys") == 0) {
        if (strcmp(val, "nokia") == 0) cfg->softkey_mode = MIDP_SOFTKEY_NOKIA;
        else if (strcmp(val, "siemens") == 0) cfg->softkey_mode = MIDP_SOFTKEY_SIEMENS;
        else if (strcmp(val, "motorola") == 0) cfg->softkey_mode = MIDP_SOFTKEY_MOTOROLA;
    } else if (strcmp(key, "audio") == 0) {
        cfg->audio_enabled = parse_bool_val(val) ? 1 : 0;
    } else if (strcmp(key, "midi") == 0) {
        cfg->midi_enabled = parse_bool_val(val) ? 1 : 0;
    } else if (strcmp(key, "debug_hud") == 0) {
        cfg->debug_hud = parse_bool_val(val) ? 1 : 0;
    }
}

static void load_game_cfg(const char *cfg_path, MidpRuntimeConfig *cfg) {
    FILE *f = fopen(cfg_path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = line;
        char *v = eq + 1;
        trim_ws(k);
        trim_ws(v);
        for (char *p = k; *p; p++) *p = (char)tolower((unsigned char)*p);
        apply_cfg_line(k, v, cfg);
    }
    fclose(f);
}

static void join_path(char *out, size_t cap, const char *base, const char *rel) {
    if (!base || base[0] == '\0' || strcmp(base, ".") == 0) {
        snprintf(out, cap, "%s", rel);
    } else {
        size_t blen = strlen(base);
        char sep = (base[blen - 1] == '/' || base[blen - 1] == '\\') ? '\0' : '/';
        if (sep) {
            snprintf(out, cap, "%s/%s", base, rel);
        } else {
            snprintf(out, cap, "%s%s", base, rel);
        }
    }
}

static void resolve_exe_dir(char *out, size_t cap) {
    if (!out || cap == 0) return;
    snprintf(out, cap, ".");
#ifdef _WIN32
    char exe[512];
    DWORD n = GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe));
    if (n > 0 && n < sizeof(exe)) {
        exe[n] = '\0';
        char *slash = strrchr(exe, '\\');
        char *fslash = strrchr(exe, '/');
        if (fslash && (!slash || fslash > slash)) slash = fslash;
        if (slash && slash > exe) {
            *slash = '\0';
            snprintf(out, cap, "%s", exe);
        }
    }
#else
    char exe[512];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = '\0';
        char *slash = strrchr(exe, '/');
        if (slash && slash > exe) {
            *slash = '\0';
            snprintf(out, cap, "%s", exe);
        }
    }
#endif
}

bool midp_runtime_init(const MidpRuntimeConfig *cfg) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    if (cfg) {
        g_cfg = *cfg;
    }
    if (!g_cfg.game_title) g_cfg.game_title = "jar2pocketgo";
    if (!g_cfg.base_dir || g_cfg.base_dir[0] == '\0' || strcmp(g_cfg.base_dir, ".") == 0) {
        resolve_exe_dir(g_resolved_base_dir, sizeof(g_resolved_base_dir));
        g_cfg.base_dir = g_resolved_base_dir;
    }
    if (g_cfg.virtual_width <= 0) g_cfg.virtual_width = 240;
    if (g_cfg.virtual_height <= 0) g_cfg.virtual_height = 320;

    const char *env_headless = getenv("MIDP_HEADLESS");
    if (env_headless && parse_bool_val(env_headless)) {
        g_cfg.headless = 1;
    }
    const char *env_profile = getenv("MIDP_PROFILE");
    g_profile_enabled = (env_profile && parse_bool_val(env_profile)) ? 1u : 0u;
    const char *env_frames = getenv("MIDP_HEADLESS_FRAMES");
    if (env_frames) {
        int nf = atoi(env_frames);
        if (nf > 0) g_headless_max_frames = (uint32_t)nf;
    }
    g_headless_dump_bmp = getenv("MIDP_DUMP_BMP");
    if (g_cfg.headless) {
        init_headless_scripts();
    }

    if (!g_cfg.headless) {
        char log_path[512];
        join_path(log_path, sizeof(log_path), g_cfg.base_dir, "jar2pocketgo.log");
        const char *env_log_stderr = getenv("MIDP_LOG_STDERR");
        const char *env_verbose = getenv("MIDP_VERBOSE");
        bool keep_stderr = (env_log_stderr && parse_bool_val(env_log_stderr)) ||
                           (env_verbose && parse_bool_val(env_verbose));
#ifndef _WIN32
        if (keep_stderr) {
            setvbuf(stderr, NULL, _IONBF, 0);
            g_diag_log = fopen(log_path, "w");
        } else {
            if (freopen(log_path, "w", stderr) != NULL) {
                setvbuf(stderr, NULL, _IONBF, 0);
            }
        }
        install_crash_handlers();
#else
        (void)keep_stderr;
        g_diag_log = fopen(log_path, "w");
#endif
        midp_diag_log("BOOT", g_cfg.base_dir);
    }

    char cfg_path[512];
    char pak_path[512];
    char res_path[512];
    char rms_path[512];
    join_path(cfg_path, sizeof(cfg_path), g_cfg.base_dir, "game.cfg");
    join_path(pak_path, sizeof(pak_path), g_cfg.base_dir, "data.pak");
    join_path(res_path, sizeof(res_path), g_cfg.base_dir, "res");
    join_path(rms_path, sizeof(rms_path), g_cfg.base_dir, "rms");

    load_game_cfg(cfg_path, &g_cfg);

    if (!midp_plat_init(g_cfg.game_title, MIDP_HW_WIDTH, MIDP_HW_HEIGHT,
                        g_cfg.headless != 0)) {
        midp_diag_log("ERR", "midp_plat_init failed");
        return false;
    }
    if (!midp_gfx_init(g_cfg.virtual_width, g_cfg.virtual_height,
                       (MidpScaleMode)g_cfg.scale_mode)) {
        midp_diag_log("ERR", "midp_gfx_init failed");
        midp_plat_shutdown();
        return false;
    }
    midp_input_init((MidpSoftkeyPreset)g_cfg.softkey_mode);
    midp_input_load_cfg(cfg_path);
    if (!midp_pak_init(pak_path, res_path)) {
        midp_diag_log("WARN", "data.pak not found or invalid");
    }
    midp_rms_init(rms_path);
    if (!midp_audio_init(g_cfg.audio_enabled != 0, g_cfg.midi_enabled != 0)) {
        midp_diag_log("WARN", "audio init failed; continuing silent");
    }

    midp_diag_log("BOOT", "runtime initialized");

    g_quit_requested = false;
    g_frame_count = 0;
    g_fps_x10 = 0;
    g_fps_window_frames = 0;
    g_fps_window_start_ms = midp_plat_ticks_ms();
    g_prof_win_start_ms = g_fps_window_start_ms;
    g_prof_win_frames = 0;
    g_prof_3d_ms = 0;
    g_prof_3d_calls = 0;
    g_prof_3d_tris = 0;
    g_prof_draw_rgb_ms = 0;
    g_prof_present_ms = 0;
    g_prof_blit_ms = 0;
    g_prof_gc_ms = 0;
    g_prof_gc_count = 0;
    g_prof_gc_full = 0;
    return true;
}

void midp_runtime_shutdown(void) {
    midp_diag_log("BOOT", "runtime shutdown");
    if (g_headless_dump_bmp && g_headless_dump_bmp[0] != '\0') {
        midp_gfx_dump_bmp(g_headless_dump_bmp);
    }
    midp_audio_shutdown();
    midp_rms_shutdown();
    midp_pak_shutdown();
    midp_gfx_shutdown();
    midp_plat_shutdown();
    if (g_diag_log) {
        fclose(g_diag_log);
        g_diag_log = NULL;
    }
}

bool midp_runtime_tick(void) {
    bool rotate90 = (midp_gfx_get_scale_mode() == MIDP_SCALE_ROTATE90);
    if (!midp_plat_poll_events(rotate90)) {
        g_quit_requested = true;
    }
    midp_input_tick(midp_plat_ticks_ms());
    if (midp_overlay_consume_dirty()) {
        midp_gfx_present();
    }

    g_frame_count++;
    step_headless_scripts(rotate90);
    g_fps_window_frames++;
    uint32_t now = midp_plat_ticks_ms();
    uint32_t elapsed = now - g_fps_window_start_ms;
    if (elapsed >= 500u) {
        g_fps_x10 = (g_fps_window_frames * 10000u) / elapsed;
        g_fps_window_frames = 0;
        g_fps_window_start_ms = now;
    }

    if (g_profile_enabled) {
        g_prof_win_frames++;
        uint32_t p_elapsed = now - g_prof_win_start_ms;
        if (p_elapsed >= 2000u) {
            uint32_t prof_fps_x10 = (g_prof_win_frames * 10000u) / p_elapsed;
            uint32_t accounted = g_prof_3d_ms + g_prof_draw_rgb_ms + g_prof_present_ms + g_prof_gc_ms;
            uint32_t other_ms = (p_elapsed > accounted) ? (p_elapsed - accounted) : 0u;
            fprintf(stderr,
                    "[PROF] fps=%u.%u frames=%u elapsed=%ums 3d=%ums(calls=%u,tris=%u) drawrgb=%ums present=%ums(blit=%ums) gc=%ums(n=%u,full=%u) other=%ums\n",
                    prof_fps_x10 / 10u, prof_fps_x10 % 10u,
                    g_prof_win_frames, p_elapsed,
                    g_prof_3d_ms, g_prof_3d_calls, g_prof_3d_tris,
                    g_prof_draw_rgb_ms, g_prof_present_ms, g_prof_blit_ms,
                    g_prof_gc_ms, g_prof_gc_count, g_prof_gc_full, other_ms);
            fflush(stderr);
            g_prof_win_start_ms = now;
            g_prof_win_frames = 0;
            g_prof_3d_ms = 0;
            g_prof_3d_calls = 0;
            g_prof_3d_tris = 0;
            g_prof_draw_rgb_ms = 0;
            g_prof_present_ms = 0;
            g_prof_blit_ms = 0;
            g_prof_gc_ms = 0;
            g_prof_gc_count = 0;
            g_prof_gc_full = 0;
        }
    }

    if (g_headless_max_frames > 0 && g_frame_count >= g_headless_max_frames) {
        g_quit_requested = true;
    }
    return !g_quit_requested;
}

void midp_runtime_request_quit(void) {
    g_quit_requested = true;
}

bool midp_runtime_quit_requested(void) {
    return g_quit_requested;
}

uint32_t midp_ticks_ms(void) {
    return midp_plat_ticks_ms();
}

void midp_sleep_ms(uint32_t ms) {
    midp_plat_sleep_ms(ms);
}

void midp_stats_get(MidpRuntimeStats *out_stats) {
    if (!out_stats) return;
    uint32_t img_bytes = 0, img_count = 0;
    midp_image_get_pool_stats(&img_bytes, &img_count);
    out_stats->fps_x10 = g_fps_x10;
    out_stats->frame_count = g_frame_count;
    out_stats->native_image_bytes = img_bytes;
    out_stats->native_image_count = img_count;
    out_stats->java_heap_used_bytes = g_java_heap_used;
    out_stats->java_heap_max_bytes = g_java_heap_max;
    out_stats->active_threads = g_active_threads;
}

void midp_stats_set_java_heap(uint32_t used_bytes, uint32_t max_bytes, uint32_t threads) {
    g_java_heap_used = used_bytes;
    g_java_heap_max = max_bytes;
    g_active_threads = threads;
}

uint8_t midp_core_debug_hud_enabled(void) {
    return g_cfg.debug_hud;
}

void midp_core_set_debug_hud(uint8_t enabled) {
    g_cfg.debug_hud = enabled ? 1 : 0;
}

bool midp_profile_enabled(void) {
    return g_profile_enabled != 0u;
}

void midp_profile_add_3d(uint32_t dt_ms, uint32_t draws, uint32_t tris) {
    g_prof_3d_ms += dt_ms;
    g_prof_3d_calls += draws;
    g_prof_3d_tris += tris;
}

void midp_profile_add_draw_rgb(uint32_t dt_ms) {
    g_prof_draw_rgb_ms += dt_ms;
}

void midp_profile_add_present(uint32_t total_ms, uint32_t blit_ms) {
    g_prof_present_ms += total_ms;
    g_prof_blit_ms += blit_ms;
}

void midp_profile_add_gc(uint32_t dt_ms, int32_t is_full) {
    g_prof_gc_ms += dt_ms;
    g_prof_gc_count++;
    if (is_full) g_prof_gc_full++;
}
