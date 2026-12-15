#include "midp_input.h"
#include "../core/midp_core.h"
#include "../gfx/midp_gfx.h"
#include "../platform/midp_platform.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void midp_hw_draw_text(uint16_t *hw_fb, int32_t hw_w, int32_t hw_h,
                              int32_t x, int32_t y, const char *ascii, uint16_t color);
extern void midp_hw_fill_rect(uint16_t *hw_fb, int32_t hw_w, int32_t hw_h,
                              int32_t x, int32_t y, int32_t w, int32_t h, uint16_t color);
extern uint8_t midp_core_debug_hud_enabled(void);
extern void midp_core_set_debug_hud(uint8_t enabled);

#define INPUT_QUEUE_CAP    64
#define REPEAT_INITIAL_MS  180u
#define REPEAT_INTERVAL_MS 55u

static MidpKeyConfig g_kcfg;
static MidpKeyEvent g_queue[INPUT_QUEUE_CAP];
static int32_t g_q_head = 0;
static int32_t g_q_tail = 0;

static bool g_phys_held[MIDP_BTN_COUNT];
static uint32_t g_phys_next_repeat_ms[MIDP_BTN_COUNT];
static int32_t g_sel_active_code[MIDP_BTN_COUNT];
static uint32_t g_gc_held_mask = 0;
static uint32_t g_gc_latch_mask = 0;

/* Select overlay state */
static bool g_select_held = false;
static bool g_select_combo_used = false;
static bool g_overlay_open = false;
static bool g_overlay_dirty = false;
static int32_t g_ov_col = 1; /* 0..2 = keypad, 3 = menu column */
static int32_t g_ov_row = 1; /* 0..3 */
static int32_t g_ov_virtual_key = 0;

static void push_key_event_ex(int32_t code, bool pressed, bool is_repeat) {
    int32_t next = (g_q_tail + 1) % INPUT_QUEUE_CAP;
    if (next == g_q_head) {
        g_q_head = (g_q_head + 1) % INPUT_QUEUE_CAP;
    }
    g_queue[g_q_tail].key_code = code;
    g_queue[g_q_tail].is_pressed = pressed ? 1 : 0;
    g_queue[g_q_tail].is_repeat = is_repeat ? 1 : 0;
    g_q_tail = next;
}

static void push_key_event(int32_t code, bool pressed) {
    push_key_event_ex(code, pressed, false);
}

static uint32_t action_bit_for_key(int32_t key_code) {
    switch (key_code) {
        case MIDP_KEY_UP:
        case MIDP_KEY_NUM2: return MIDP_GC_UP_PRESSED;
        case MIDP_KEY_DOWN:
        case MIDP_KEY_NUM8: return MIDP_GC_DOWN_PRESSED;
        case MIDP_KEY_LEFT:
        case MIDP_KEY_NUM4: return MIDP_GC_LEFT_PRESSED;
        case MIDP_KEY_RIGHT:
        case MIDP_KEY_NUM6: return MIDP_GC_RIGHT_PRESSED;
        case MIDP_KEY_FIRE:
        case MIDP_KEY_NUM5: return MIDP_GC_FIRE_PRESSED;
        case MIDP_KEY_NUM7: return MIDP_GC_GAME_A_PRESSED;
        case MIDP_KEY_NUM9: return MIDP_GC_GAME_B_PRESSED;
        case MIDP_KEY_NUM1: return MIDP_GC_GAME_C_PRESSED;
        case MIDP_KEY_NUM3: return MIDP_GC_GAME_D_PRESSED;
        default:            return 0u;
    }
}

static void recompute_gc_held(void) {
    uint32_t m = 0;
    for (int32_t i = 0; i < MIDP_BTN_COUNT; i++) {
        if (g_sel_active_code[i] != 0) {
            m |= action_bit_for_key(g_sel_active_code[i]);
        } else if (g_phys_held[i] && g_kcfg.bindings[i] != 0) {
            m |= action_bit_for_key(g_kcfg.bindings[i]);
        }
    }
    if (g_ov_virtual_key != 0) {
        m |= action_bit_for_key(g_ov_virtual_key);
    }
    g_gc_held_mask = m;
    g_gc_latch_mask |= m;
}

void midp_input_init(MidpSoftkeyPreset preset) {
    memset(&g_kcfg, 0, sizeof(g_kcfg));
    memset(g_phys_held, 0, sizeof(g_phys_held));
    memset(g_phys_next_repeat_ms, 0, sizeof(g_phys_next_repeat_ms));
    memset(g_sel_active_code, 0, sizeof(g_sel_active_code));
    g_q_head = g_q_tail = 0;
    g_gc_held_mask = 0;
    g_gc_latch_mask = 0;
    g_select_held = false;
    g_select_combo_used = false;
    g_overlay_open = false;
    g_ov_virtual_key = 0;
    g_kcfg.softkey_preset = preset;

    g_kcfg.bindings[MIDP_BTN_UP]    = MIDP_KEY_UP;
    g_kcfg.bindings[MIDP_BTN_DOWN]  = MIDP_KEY_DOWN;
    g_kcfg.bindings[MIDP_BTN_LEFT]  = MIDP_KEY_LEFT;
    g_kcfg.bindings[MIDP_BTN_RIGHT] = MIDP_KEY_RIGHT;
    g_kcfg.bindings[MIDP_BTN_A]     = MIDP_KEY_FIRE;
    g_kcfg.bindings[MIDP_BTN_X]     = MIDP_KEY_UP;
    g_kcfg.bindings[MIDP_BTN_Y]     = MIDP_KEY_NUM9;
    g_kcfg.bindings[MIDP_BTN_L1]    = MIDP_KEY_STAR;
    g_kcfg.bindings[MIDP_BTN_R1]    = MIDP_KEY_POUND;
    g_kcfg.bindings[MIDP_BTN_L2]    = MIDP_KEY_NUM1;
    g_kcfg.bindings[MIDP_BTN_R2]    = MIDP_KEY_NUM3;

    if (preset == MIDP_SOFTKEY_SIEMENS) {
        g_kcfg.bindings[MIDP_BTN_START] = -1;
        g_kcfg.bindings[MIDP_BTN_B]     = -4;
    } else if (preset == MIDP_SOFTKEY_MOTOROLA) {
        g_kcfg.bindings[MIDP_BTN_START] = -21;
        g_kcfg.bindings[MIDP_BTN_B]     = -22;
    } else {
        g_kcfg.bindings[MIDP_BTN_START] = MIDP_KEY_SOFT1;
        g_kcfg.bindings[MIDP_BTN_B]     = MIDP_KEY_SOFT2;
    }
}

void midp_input_set_binding(MidpPhysicalButton btn, int32_t j2me_keycode) {
    if (btn >= 0 && btn < MIDP_BTN_COUNT) {
        g_kcfg.bindings[btn] = j2me_keycode;
    }
}

void midp_input_load_cfg(const char *cfg_path) {
    if (!cfg_path) return;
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
        while (*k == ' ' || *k == '\t') k++;
        size_t klen = strlen(k);
        while (klen > 0 && (k[klen - 1] == ' ' || k[klen - 1] == '\t' || k[klen - 1] == '\r' || k[klen - 1] == '\n')) {
            k[--klen] = '\0';
        }
        for (char *p = k; *p; p++) *p = (char)tolower((unsigned char)*p);
        bool is_sel = (strncmp(k, "sel_", 4) == 0);
        if (!is_sel && strncmp(k, "key_", 4) != 0) continue;
        int32_t code = atoi(v);
        if (code == 0) continue;

        static const struct { const char *name; MidpPhysicalButton btn; } btn_tbl[] = {
            { "up", MIDP_BTN_UP }, { "down", MIDP_BTN_DOWN },
            { "left", MIDP_BTN_LEFT }, { "right", MIDP_BTN_RIGHT },
            { "a", MIDP_BTN_A }, { "b", MIDP_BTN_B },
            { "x", MIDP_BTN_X }, { "y", MIDP_BTN_Y },
            { "l1", MIDP_BTN_L1 }, { "r1", MIDP_BTN_R1 },
            { "l2", MIDP_BTN_L2 }, { "r2", MIDP_BTN_R2 },
            { "start", MIDP_BTN_START }
        };
        const char *suffix = k + 4;
        for (size_t i = 0; i < sizeof(btn_tbl) / sizeof(btn_tbl[0]); i++) {
            if (strcmp(suffix, btn_tbl[i].name) == 0) {
                if (is_sel) {
                    g_kcfg.sel_bindings[btn_tbl[i].btn] = code;
                } else {
                    midp_input_set_binding(btn_tbl[i].btn, code);
                }
                break;
            }
        }
    }
    fclose(f);
}

static int32_t overlay_cell_keycode(int32_t row, int32_t col) {
    static const int32_t grid[4][3] = {
        { MIDP_KEY_NUM1, MIDP_KEY_NUM2, MIDP_KEY_NUM3 },
        { MIDP_KEY_NUM4, MIDP_KEY_NUM5, MIDP_KEY_NUM6 },
        { MIDP_KEY_NUM7, MIDP_KEY_NUM8, MIDP_KEY_NUM9 },
        { MIDP_KEY_STAR, MIDP_KEY_NUM0, MIDP_KEY_POUND }
    };
    if (row >= 0 && row < 4 && col >= 0 && col < 3) return grid[row][col];
    return 0;
}

static void release_all_dpad(void) {
    static const MidpPhysicalButton dirs[4] = {
        MIDP_BTN_UP, MIDP_BTN_DOWN, MIDP_BTN_LEFT, MIDP_BTN_RIGHT
    };
    for (int i = 0; i < 4; i++) {
        if (g_phys_held[dirs[i]]) {
            g_phys_held[dirs[i]] = false;
            if (g_kcfg.bindings[dirs[i]] != 0) {
                push_key_event(g_kcfg.bindings[dirs[i]], false);
            }
        }
    }
    recompute_gc_held();
}

static void cycle_scale_mode(int32_t delta) {
    release_all_dpad();
    int32_t m = ((int32_t)midp_gfx_get_scale_mode() + delta + 4) % 4;
    midp_gfx_set_scale_mode((MidpScaleMode)m);
    g_overlay_dirty = true;
}

static void handle_overlay_button(MidpPhysicalButton btn, bool pressed) {
    if (!pressed) {
        if (btn == MIDP_BTN_A && g_ov_virtual_key != 0) {
            push_key_event(g_ov_virtual_key, false);
            g_ov_virtual_key = 0;
            recompute_gc_held();
        }
        return;
    }

    if (btn == MIDP_BTN_B) {
        if (g_ov_virtual_key != 0) {
            push_key_event(g_ov_virtual_key, false);
            g_ov_virtual_key = 0;
        }
        g_overlay_open = false;
        g_overlay_dirty = true;
        recompute_gc_held();
        return;
    }

    if (btn == MIDP_BTN_UP)    { g_ov_row = (g_ov_row + 3) % 4; g_overlay_dirty = true; }
    if (btn == MIDP_BTN_DOWN)  { g_ov_row = (g_ov_row + 1) % 4; g_overlay_dirty = true; }
    if (btn == MIDP_BTN_LEFT)  { g_ov_col = (g_ov_col + 3) % 4; g_overlay_dirty = true; }
    if (btn == MIDP_BTN_RIGHT) { g_ov_col = (g_ov_col + 1) % 4; g_overlay_dirty = true; }

    if (btn == MIDP_BTN_A) {
        g_overlay_dirty = true;
        if (g_ov_col < 3) {
            int32_t kc = overlay_cell_keycode(g_ov_row, g_ov_col);
            if (kc != 0) {
                g_ov_virtual_key = kc;
                push_key_event(kc, true);
                recompute_gc_held();
            }
        } else {
            if (g_ov_row == 0) {
                cycle_scale_mode(1);
            } else if (g_ov_row == 1) {
                midp_core_set_debug_hud(midp_core_debug_hud_enabled() ? 0 : 1);
            } else if (g_ov_row == 2) {
                g_overlay_open = false;
            } else if (g_ov_row == 3) {
                g_overlay_open = false;
                midp_runtime_request_quit();
            }
        }
    }
}

/* Matches ROT90 CCW presentation (game bottom at D-Pad left, game top at ABXY right) */
static MidpPhysicalButton apply_dpad_rotation(MidpPhysicalButton btn, bool rotate90) {
    if (!rotate90) return btn;
    switch (btn) {
        case MIDP_BTN_UP:    return MIDP_BTN_LEFT;
        case MIDP_BTN_RIGHT: return MIDP_BTN_UP;
        case MIDP_BTN_DOWN:  return MIDP_BTN_RIGHT;
        case MIDP_BTN_LEFT:  return MIDP_BTN_DOWN;
        default:             return btn;
    }
}

static bool is_repeatable_keycode(int32_t code) {
    switch (code) {
        case MIDP_KEY_UP:
        case MIDP_KEY_DOWN:
        case MIDP_KEY_LEFT:
        case MIDP_KEY_RIGHT:
        case MIDP_KEY_NUM2:
        case MIDP_KEY_NUM4:
        case MIDP_KEY_NUM6:
        case MIDP_KEY_NUM8:
            return true;
        default:
            return false;
    }
}

static bool any_other_held_for_code(MidpPhysicalButton exclude_btn, int32_t code) {
    if (code == 0) return false;
    for (int32_t i = 0; i < MIDP_BTN_COUNT; i++) {
        if ((MidpPhysicalButton)i != exclude_btn && g_phys_held[i] && g_kcfg.bindings[i] == code) {
            return true;
        }
    }
    return false;
}

static void preserve_held_horiz_direction(int32_t acting_code, uint32_t now_ms) {
    if (acting_code == MIDP_KEY_LEFT || acting_code == MIDP_KEY_RIGHT) return;
    static const MidpPhysicalButton dirs[2] = { MIDP_BTN_LEFT, MIDP_BTN_RIGHT };
    for (int i = 0; i < 2; i++) {
        MidpPhysicalButton dir = dirs[i];
        int32_t dcode = g_kcfg.bindings[dir];
        if (g_phys_held[dir] && (dcode == MIDP_KEY_LEFT || dcode == MIDP_KEY_RIGHT)) {
            push_key_event_ex(dcode, true, true);
            uint32_t next = now_ms + REPEAT_INTERVAL_MS;
            g_phys_next_repeat_ms[dir] = next ? next : 1u;
        }
    }
}

void midp_input_on_physical_button(MidpPhysicalButton btn, bool pressed, bool rotate90_active) {
    if (btn < 0 || btn >= MIDP_BTN_COUNT) return;

    if (btn == MIDP_BTN_SELECT) {
        if (pressed) {
            g_select_held = true;
            g_select_combo_used = false;
        } else {
            if (g_select_held && !g_select_combo_used) {
                g_overlay_open = !g_overlay_open;
                g_overlay_dirty = true;
                if (!g_overlay_open && g_ov_virtual_key != 0) {
                    push_key_event(g_ov_virtual_key, false);
                    g_ov_virtual_key = 0;
                    recompute_gc_held();
                }
            }
            g_select_held = false;
        }
        return;
    }

    MidpPhysicalButton mapped_btn = apply_dpad_rotation(btn, rotate90_active);

    if (!pressed && g_sel_active_code[btn] != 0) {
        push_key_event(g_sel_active_code[btn], false);
        g_sel_active_code[btn] = 0;
        recompute_gc_held();
        return;
    }

    if (g_select_held && pressed && !g_overlay_open) {
        if (btn == MIDP_BTN_START) {
            g_select_combo_used = true;
            midp_runtime_request_quit();
            return;
        }
        if (btn == MIDP_BTN_L1) {
            g_select_combo_used = true;
            cycle_scale_mode(-1);
            return;
        }
        if (btn == MIDP_BTN_R1) {
            g_select_combo_used = true;
            cycle_scale_mode(1);
            return;
        }
        if (g_kcfg.sel_bindings[mapped_btn] != 0) {
            g_select_combo_used = true;
            g_sel_active_code[btn] = g_kcfg.sel_bindings[mapped_btn];
            push_key_event(g_sel_active_code[btn], true);
            recompute_gc_held();
            return;
        }
    }

    if (g_overlay_open) {
        handle_overlay_button(btn, pressed);
        return;
    }

    if (g_phys_held[mapped_btn] == pressed) return;
    g_phys_held[mapped_btn] = pressed;

    int32_t j2me_code = g_kcfg.bindings[mapped_btn];
    uint32_t now_ms = midp_plat_ticks_ms();
    if (pressed) {
        if (is_repeatable_keycode(j2me_code)) {
            uint32_t next = now_ms + REPEAT_INITIAL_MS;
            g_phys_next_repeat_ms[mapped_btn] = next ? next : 1u;
        } else {
            g_phys_next_repeat_ms[mapped_btn] = 0;
        }
        if (j2me_code != 0) {
            push_key_event_ex(j2me_code, true, false);
            preserve_held_horiz_direction(j2me_code, now_ms);
        }
    } else {
        g_phys_next_repeat_ms[mapped_btn] = 0;
        if (j2me_code != 0) {
            if (!any_other_held_for_code(mapped_btn, j2me_code)) {
                push_key_event_ex(j2me_code, false, false);
            }
            preserve_held_horiz_direction(j2me_code, now_ms);
        }
    }
    recompute_gc_held();
}

void midp_input_tick(uint32_t now_ms) {
    if (g_overlay_open || g_select_held) return;
    for (int32_t i = 0; i < MIDP_BTN_COUNT; i++) {
        if (!g_phys_held[i] || g_phys_next_repeat_ms[i] == 0) continue;
        int32_t code = g_kcfg.bindings[i];
        if (!is_repeatable_keycode(code)) {
            g_phys_next_repeat_ms[i] = 0;
            continue;
        }
        if ((int32_t)(now_ms - g_phys_next_repeat_ms[i]) >= 0) {
            push_key_event_ex(code, true, true);
            uint32_t next = now_ms + REPEAT_INTERVAL_MS;
            g_phys_next_repeat_ms[i] = next ? next : 1u;
        }
    }
}

bool midp_input_pop_event(MidpKeyEvent *out_evt) {
    if (!out_evt || g_q_head == g_q_tail) return false;
    *out_evt = g_queue[g_q_head];
    g_q_head = (g_q_head + 1) % INPUT_QUEUE_CAP;
    return true;
}

uint32_t midp_input_get_gamecanvas_states(void) {
    uint32_t res = g_gc_latch_mask | g_gc_held_mask;
    g_gc_latch_mask = g_gc_held_mask;
    return res;
}

int32_t midp_input_get_game_action(int32_t key_code) {
    switch (key_code) {
        case MIDP_KEY_UP:
        case MIDP_KEY_NUM2: return MIDP_GAME_UP;
        case MIDP_KEY_DOWN:
        case MIDP_KEY_NUM8: return MIDP_GAME_DOWN;
        case MIDP_KEY_LEFT:
        case MIDP_KEY_NUM4: return MIDP_GAME_LEFT;
        case MIDP_KEY_RIGHT:
        case MIDP_KEY_NUM6: return MIDP_GAME_RIGHT;
        case MIDP_KEY_FIRE:
        case MIDP_KEY_NUM5: return MIDP_GAME_FIRE;
        case MIDP_KEY_NUM7: return MIDP_GAME_A;
        case MIDP_KEY_NUM9: return MIDP_GAME_B;
        case MIDP_KEY_NUM1: return MIDP_GAME_C;
        case MIDP_KEY_NUM3: return MIDP_GAME_D;
        default:            return 0;
    }
}

int32_t midp_input_get_key_code(int32_t game_action) {
    switch (game_action) {
        case MIDP_GAME_UP:    return MIDP_KEY_UP;
        case MIDP_GAME_DOWN:  return MIDP_KEY_DOWN;
        case MIDP_GAME_LEFT:  return MIDP_KEY_LEFT;
        case MIDP_GAME_RIGHT: return MIDP_KEY_RIGHT;
        case MIDP_GAME_FIRE:  return MIDP_KEY_FIRE;
        case MIDP_GAME_A:     return MIDP_KEY_NUM7;
        case MIDP_GAME_B:     return MIDP_KEY_NUM9;
        case MIDP_GAME_C:     return MIDP_KEY_NUM1;
        case MIDP_GAME_D:     return MIDP_KEY_NUM3;
        default:              return 0;
    }
}

bool midp_overlay_is_open(void) {
    return g_overlay_open;
}

bool midp_overlay_consume_dirty(void) {
    bool d = g_overlay_dirty;
    g_overlay_dirty = false;
    return d;
}

void midp_overlay_render(uint16_t *hw_rgb565, int32_t hw_w, int32_t hw_h) {
    if (!g_overlay_open || !hw_rgb565) return;

    int32_t bx = 46, by = 34, bw = 228, bh = 172;
    /* Dim background inside modal */
    for (int32_t y = by; y < by + bh; y++) {
        for (int32_t x = bx; x < bx + bw; x++) {
            uint16_t p = hw_rgb565[(size_t)y * (size_t)hw_w + (size_t)x];
            hw_rgb565[(size_t)y * (size_t)hw_w + (size_t)x] = (uint16_t)(((p & 0xF7DEu) >> 1) & 0x7BEFu);
        }
    }
    midp_hw_fill_rect(hw_rgb565, hw_w, hw_h, bx, by, bw, 16, 0x18E7u);
    midp_hw_draw_text(hw_rgb565, hw_w, hw_h, bx + 6, by + 4, "POCKETGO J2ME MENU", 0xFFFFu);

    static const char *labels[4][3] = {
        { "1", "2", "3" },
        { "4", "5", "6" },
        { "7", "8", "9" },
        { "*", "0", "#" }
    };
    for (int32_t r = 0; r < 4; r++) {
        for (int32_t c = 0; c < 3; c++) {
            int32_t cx = bx + 12 + c * 36;
            int32_t cy = by + 26 + r * 32;
            bool sel = (g_ov_row == r && g_ov_col == c);
            uint16_t bg = sel ? 0x051Fu : 0x3186u;
            uint16_t fg = sel ? 0xFFFFu : 0xDEFBu;
            midp_hw_fill_rect(hw_rgb565, hw_w, hw_h, cx, cy, 30, 26, bg);
            midp_hw_draw_text(hw_rgb565, hw_w, hw_h, cx + 12, cy + 9, labels[r][c], fg);
        }
    }

    static const char *scale_names[4] = { "FIT", "CTR", "ROT90", "FULL" };
    char item0[32];
    snprintf(item0, sizeof(item0), "SCALE:%s", scale_names[(int32_t)midp_gfx_get_scale_mode() & 3]);
    const char *menu[4] = {
        item0,
        midp_core_debug_hud_enabled() ? "HUD:ON" : "HUD:OFF",
        "RESUME",
        "EXIT GAME"
    };
    for (int32_t r = 0; r < 4; r++) {
        int32_t mx = bx + 126;
        int32_t my = by + 26 + r * 32;
        bool sel = (g_ov_row == r && g_ov_col == 3);
        uint16_t bg = sel ? 0x051Fu : (r == 3 ? 0x8000u : 0x3186u);
        uint16_t fg = 0xFFFFu;
        midp_hw_fill_rect(hw_rgb565, hw_w, hw_h, mx, my, 90, 26, bg);
        midp_hw_draw_text(hw_rgb565, hw_w, hw_h, mx + 6, my + 9, menu[r], fg);
    }

    MidpRuntimeStats st;
    midp_stats_get(&st);
    char foot[48];
    snprintf(foot, sizeof(foot), "FPS:%u.%u  A:OK  B:CLOSE", st.fps_x10 / 10u, st.fps_x10 % 10u);
    midp_hw_draw_text(hw_rgb565, hw_w, hw_h, bx + 12, by + bh - 12, foot, 0xBDF7u);
}
