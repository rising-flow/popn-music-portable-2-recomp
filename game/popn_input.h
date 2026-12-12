/* popn_input -- seamless Traditional Gamepad + Pop'n Arcade (Keyboard + HID) input layer.
 *
 * Keeps standard SDL_GameController (Xbox/PS/Switch) mapped 1:1 to PSP controls at all times,
 * while routing BOTH keyboard arcade keys (default: C F V G B H N J M) AND raw HID arcade
 * controllers (SDL_Joystick) through a unified 9-button Pop'n Arcade virtual controller:
 *   - Active Gameplay: 9 buttons -> exact active 9B/7B/5B PSP lane masks (zero SOCD, reads live
 *     Key Config table at 0x000F40E8 when available).
 *   - Menus & Pause:   9 buttons -> Pop'n Arcade cabinet navigation (Red = Confirm, Blues = Up/Down,
 *     Greens = Folders L/R, Yellows = Left/Right, White L = Back, White R = Triangle/Info).
 */
#ifndef POPN_INPUT_H
#define POPN_INPUT_H

#include <psprecomp/window.h>
#include <stdint.h>
#include <stdio.h>

/* PSP controller bitmasks (matching sceCtrl) */
#define POPN_BTN_SELECT   0x0001u
#define POPN_BTN_START    0x0008u
#define POPN_BTN_UP       0x0010u
#define POPN_BTN_RIGHT    0x0020u
#define POPN_BTN_DOWN     0x0040u
#define POPN_BTN_LEFT     0x0080u
#define POPN_BTN_L        0x0100u
#define POPN_BTN_R        0x0200u
#define POPN_BTN_TRIANGLE 0x1000u
#define POPN_BTN_CIRCLE   0x2000u
#define POPN_BTN_CROSS    0x4000u
#define POPN_BTN_SQUARE   0x8000u

enum {
    POPN_SLOT_BTN1 = 0,   /* White L  */
    POPN_SLOT_BTN2 = 1,   /* Yellow L */
    POPN_SLOT_BTN3 = 2,   /* Green L  */
    POPN_SLOT_BTN4 = 3,   /* Blue L   */
    POPN_SLOT_BTN5 = 4,   /* Red      */
    POPN_SLOT_BTN6 = 5,   /* Blue R   */
    POPN_SLOT_BTN7 = 6,   /* Green R  */
    POPN_SLOT_BTN8 = 7,   /* Yellow R */
    POPN_SLOT_BTN9 = 8,   /* White R  */
    POPN_SLOT_START = 9,
    POPN_SLOT_SELECT = 10,
    POPN_SLOT_COUNT = 11
};

typedef enum {
    POPN_HID_NONE = 0,
    POPN_HID_BUTTON,      /* index 0..63 */
    POPN_HID_HAT_UP,
    POPN_HID_HAT_DOWN,
    POPN_HID_HAT_LEFT,
    POPN_HID_HAT_RIGHT,
    POPN_HID_AXIS_NEG,    /* axis 0..7 < -16000 */
    POPN_HID_AXIS_POS     /* axis 0..7 > +16000 */
} popn_hid_bind_kind;

typedef struct {
    popn_hid_bind_kind kind;
    int                index;
} popn_hid_bind;

typedef enum {
    POPN_MODE_AUTO = 0,          /* auto-detect Gameplay vs Menu/Pause from RAM */
    POPN_MODE_FORCE_GAMEPLAY = 1,/* always treat Arcade slots as 9 gameplay lanes */
    POPN_MODE_FORCE_MENU = 2     /* always treat Arcade slots as menu navigation */
} popn_arcade_mode;

typedef struct {
    int              arcade_keyboard;          /* 1: enable CFVGBHNJM unified arcade keyboard */
    int              arcade_hid;               /* 1: enable raw HID SDL_Joystick arcade input */
    int              arcade_hid_auto;          /* 1: any non-GameController HID with >=9 buttons = Arcade */
    int              kbd_menu_arrows;          /* 1: keep arrows/traditional keys active in menus */
    int              kbd_trad_in_gameplay;     /* 0: disable Z/X/A/S/Q/W in gameplay to avoid fat-finger */
    int              read_live_keyconfig;      /* 1: read live 9B table at 0x000F40E8 from guest RAM */
    int              arcade_start_combo;       /* 0=off, 1=btn1+btn9 triggers START */
    int              kbd_slots[POPN_SLOT_COUNT];      /* SDL_Scancode per slot */
    popn_hid_bind    hid_slots[POPN_SLOT_COUNT];      /* HID binding per slot */
    uint32_t         menu_map[POPN_SLOT_COUNT];       /* PSP button mask in Menus/Pause */
    char             device_match[256];        /* comma-separated name substrings or VID:PID hex */
    /* Sync / Audio / Video overlay settings (persisted in controls.cfg) */
    int              audio_offset_ms;          /* -150..+150 ms (BGM vs judgement) */
    int              visual_offset_ms;         /* -150..+150 ms (Visual notes vs judgement) */
    int              key_trim_ms;              /* 0..50 ms (keysounds ch2 trim) */
    int              master_volume;            /* 0..100 % */
    int              audio_buf_ms;             /* 10, 16, 32 ms */
    int              vsync;                    /* 1=on, 0=off */
    int              display_mode;             /* 0=windowed, 1=borderless, 2=fullscreen */
    int              active_save_slot;         /* 1..5 (Save Manager profile slot) */
} popn_input_config;

/* Initialize defaults (CFVGBHNJM, standard HID b0..b10, Pop'n cabinet menu navigation). */
void popn_input_default_config(popn_input_config *cfg);

/* Load controls.cfg over current defaults. Returns count of invalid entries (>=0), or -1 if open failed. */
int popn_input_load_config(popn_input_config *cfg, const char *path, int verbose);

/* Save full config (controls + sync/audio/video) back to controls.cfg. Returns 0 on success. */
int popn_input_save_config(const popn_input_config *cfg, const char *path);

/* Thread-safe copy/update of active runtime config. */
void popn_input_get_config(popn_input_config *out);
void popn_input_update_config(const popn_input_config *in);

/* Formatting helpers for overlay UI. */
void        popn_input_format_hid_bind(popn_hid_bind b, char *buf, size_t cap);
const char *popn_input_psp_btn_name(uint32_t bit);

/* Overlay input hook: called on the SDL input thread before game evaluation.
 * Return 1 when the overlay is open to consume all input and silence the game. */
typedef int (*popn_overlay_input_fn)(
    const uint8_t *ks, int ks_len,
    const psp_raw_joy_state *joys, int njoys,
    uint32_t traditional_buttons, uint32_t kbd_buttons);
void popn_input_set_overlay_hook(popn_overlay_input_fn fn);

/* Install config + register window.c callbacks (classifier, input hook, F6 hotkey). */
void popn_input_install(const popn_input_config *cfg);

/* Print active configuration summary. */
void popn_input_print_config(const popn_input_config *cfg, FILE *out);

/* Query/set mode override (AUTO / FORCE_GAMEPLAY / FORCE_MENU). */
popn_arcade_mode popn_input_get_mode(void);
void popn_input_set_mode(popn_arcade_mode mode);

/* Live RAM check: returns 1 when Pop'n Music Portable 2 is in active unpaused rhythm gameplay. */
int popn_input_is_gameplay_active(void);

/* Read active 9-lane PSP bitmasks (live RAM table at 0x000F40E8 if valid, else built-in default). */
void popn_input_get_lane_masks(uint32_t out_masks[9]);

/* Pure evaluation function (also used by automated self-tests).
 * `state_prev_gameplay` and `state_masked_slots` maintain anti-ghosting across mode transitions. */
uint32_t popn_input_eval_pure(
    const popn_input_config *cfg,
    const uint8_t *ks, int ks_len, int alt,
    const psp_raw_joy_state *joys, int njoys,
    uint32_t traditional_buttons, uint32_t kbd_buttons,
    int is_gameplay, const uint32_t lane_masks[9],
    int *state_prev_gameplay, uint32_t *state_masked_slots);

/* Device classifier (exposed for --list-controllers and self-tests). */
int popn_input_classify_device(const popn_input_config *cfg,
                               const char *name, uint16_t vid, uint16_t pid,
                               int is_gamecontroller, int num_buttons);

/* Automated unit/integration self-test suite (--test-controls). Returns 0 if all pass. */
int popn_input_run_self_tests(const char *config_path);

/* List connected SDL controllers / raw HID joysticks (--list-controllers) and optionally monitor HID presses. */
int popn_input_list_controllers(const popn_input_config *cfg, int monitor_seconds);

#endif
