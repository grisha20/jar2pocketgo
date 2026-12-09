#ifndef MIDP_INPUT_H
#define MIDP_INPUT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Standard J2ME Canvas keycodes */
enum {
    MIDP_KEY_NUM0  = 48,
    MIDP_KEY_NUM1  = 49,
    MIDP_KEY_NUM2  = 50,
    MIDP_KEY_NUM3  = 51,
    MIDP_KEY_NUM4  = 52,
    MIDP_KEY_NUM5  = 53,
    MIDP_KEY_NUM6  = 54,
    MIDP_KEY_NUM7  = 55,
    MIDP_KEY_NUM8  = 56,
    MIDP_KEY_NUM9  = 57,
    MIDP_KEY_STAR  = 42,
    MIDP_KEY_POUND = 35,

    MIDP_KEY_UP    = -1,
    MIDP_KEY_DOWN  = -2,
    MIDP_KEY_LEFT  = -3,
    MIDP_KEY_RIGHT = -4,
    MIDP_KEY_FIRE  = -5,
    MIDP_KEY_SOFT1 = -6,
    MIDP_KEY_SOFT2 = -7
};

/* J2ME Canvas Game Actions */
enum {
    MIDP_GAME_UP     = 1,
    MIDP_GAME_DOWN   = 6,
    MIDP_GAME_LEFT   = 2,
    MIDP_GAME_RIGHT  = 5,
    MIDP_GAME_FIRE   = 8,
    MIDP_GAME_A      = 9,
    MIDP_GAME_B      = 10,
    MIDP_GAME_C      = 11,
    MIDP_GAME_D      = 12
};

/* J2ME GameCanvas.getKeyStates() bitmask */
enum {
    MIDP_GC_UP_PRESSED     = 1 << 1,
    MIDP_GC_LEFT_PRESSED   = 1 << 2,
    MIDP_GC_RIGHT_PRESSED  = 1 << 5,
    MIDP_GC_DOWN_PRESSED   = 1 << 6,
    MIDP_GC_FIRE_PRESSED   = 1 << 8,
    MIDP_GC_GAME_A_PRESSED = 1 << 9,
    MIDP_GC_GAME_B_PRESSED = 1 << 10,
    MIDP_GC_GAME_C_PRESSED = 1 << 11,
    MIDP_GC_GAME_D_PRESSED = 1 << 12
};

/* Physical PocketGo v1 / BittBoy buttons */
typedef enum MidpPhysicalButton {
    MIDP_BTN_UP = 0,
    MIDP_BTN_DOWN,
    MIDP_BTN_LEFT,
    MIDP_BTN_RIGHT,
    MIDP_BTN_A,
    MIDP_BTN_B,
    MIDP_BTN_X,
    MIDP_BTN_Y,
    MIDP_BTN_L1,
    MIDP_BTN_R1,
    MIDP_BTN_L2,
    MIDP_BTN_R2,
    MIDP_BTN_START,
    MIDP_BTN_SELECT,
    MIDP_BTN_COUNT
} MidpPhysicalButton;

typedef enum MidpSoftkeyPreset {
    MIDP_SOFTKEY_NOKIA    = 0, /* -6 / -7 */
    MIDP_SOFTKEY_SIEMENS  = 1, /* -1 / -4 */
    MIDP_SOFTKEY_MOTOROLA = 2  /* -21 / -22 */
} MidpSoftkeyPreset;

typedef struct MidpKeyEvent {
    int32_t key_code;
    uint8_t is_pressed; /* 1 = down, 0 = up */
    uint8_t is_repeat;
} MidpKeyEvent;

typedef struct MidpKeyConfig {
    int32_t bindings[MIDP_BTN_COUNT];
    int32_t sel_bindings[MIDP_BTN_COUNT];
    MidpSoftkeyPreset softkey_preset;
} MidpKeyConfig;

void midp_input_init(MidpSoftkeyPreset preset);
void midp_input_load_cfg(const char *cfg_path);
void midp_input_set_binding(MidpPhysicalButton btn, int32_t j2me_keycode);

/* Called by platform HAL when physical button state changes */
void midp_input_on_physical_button(MidpPhysicalButton btn, bool pressed, bool rotate90_active);
void midp_input_tick(uint32_t now_ms);

/* Polled by Java Canvas / GameCanvas runtime */
bool midp_input_pop_event(MidpKeyEvent *out_evt);
uint32_t midp_input_get_gamecanvas_states(void);
int32_t midp_input_get_game_action(int32_t key_code);
int32_t midp_input_get_key_code(int32_t game_action);

/* Select overlay + virtual numpad */
bool midp_overlay_is_open(void);
bool midp_overlay_consume_dirty(void);
void midp_overlay_render(uint16_t *hw_rgb565, int32_t hw_w, int32_t hw_h);

#ifdef __cplusplus
}
#endif

#endif /* MIDP_INPUT_H */
