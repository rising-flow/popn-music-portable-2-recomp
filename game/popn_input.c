/* popn_input.c -- Traditional Gamepad + Pop'n Arcade (Keyboard + Raw HID) input layer. */

#include "popn_input.h"

#include <psprecomp/log.h>
#include <psprecomp/mem.h>
#include <SDL.h>

#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Pop'n Music Portable 2 (ULJM05959) verified guest RAM addresses (eboot.elf). */
#define POPN2_SCENE_PTR_ADDR       0x001328B0u /* active Scene* pointer */
#define POPN2_SCENE_VTABLE_OFF     40u         /* *(scene + 40) = C++ vtable */
#define POPN2_RHYTHM_VTABLE        0x000F6F18u /* Rhythm Gameplay scene vtable (Free/Party/Battle/Train) */
#define POPN2_RHYTHM_STATUS_OFF    260u        /* *(scene + 260) == *(0x00199230) + 736 */
#define POPN2_RHYTHM_MGR_PTR_ADDR  0x00199230u /* Rhythm manager singleton */
#define POPN2_KEYCFG_TBL_PTR_ADDR  0x000F40E8u /* [0]=9B, [1]=7B, [2]=5B active lane mask tables */

/* Default 9-button lane bitmasks verified from eboot.elf (0xEC3C4, 0xEC3E8, 0xEC40C).
 * These single-bit masks match 9B (lanes 1..9), 7B (lanes 2..8) and 5B (lanes 3..7) simultaneously! */
static const uint32_t k_default_lanes[9] = {
    POPN_BTN_LEFT,     /* Lane 1: White L  (C) */
    POPN_BTN_L,        /* Lane 2: Yellow L (F) */
    POPN_BTN_DOWN,     /* Lane 3: Green L  (V) */
    POPN_BTN_UP,       /* Lane 4: Blue L   (G) */
    POPN_BTN_SQUARE,   /* Lane 5: Red      (B) -- game accepts RIGHT|SQUARE (0x8020) in 5B/7B/9B */
    POPN_BTN_TRIANGLE, /* Lane 6: Blue R   (H) */
    POPN_BTN_CROSS,    /* Lane 7: Green R  (N) */
    POPN_BTN_R,        /* Lane 8: Yellow R (J) */
    POPN_BTN_CIRCLE    /* Lane 9: White R  (M) */
};

static const char *const k_slot_names[POPN_SLOT_COUNT] = {
    "btn1", "btn2", "btn3", "btn4", "btn5", "btn6", "btn7", "btn8", "btn9", "start", "select"
};

static const char *const k_slot_labels[POPN_SLOT_COUNT] = {
    "White L ", "Yellow L", "Green L ", "Blue L  ", "Red     ",
    "Blue R  ", "Green R ", "Yellow R", "White R ", "Start   ", "Select  "
};

static popn_input_config g_cfg;
static atomic_int        g_mode = POPN_MODE_AUTO;
static int               g_prev_gameplay = -1;
static uint32_t          g_masked_slots = 0;
static int               g_trace_scene = -1;

/* ---- String & token helpers ------------------------------------------------ */

static void trim_inplace(char *s) {
    char *p = s;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
}

static int eq_ci(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static int contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle || !*needle) return 0;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nlen) return 1;
    }
    return 0;
}

static uint32_t parse_psp_btn_name(const char *val, int *ok) {
    *ok = 1;
    if (eq_ci(val, "none") || eq_ci(val, "0")) return 0;
    if (eq_ci(val, "up"))       return POPN_BTN_UP;
    if (eq_ci(val, "down"))     return POPN_BTN_DOWN;
    if (eq_ci(val, "left"))     return POPN_BTN_LEFT;
    if (eq_ci(val, "right"))    return POPN_BTN_RIGHT;
    if (eq_ci(val, "circle"))   return POPN_BTN_CIRCLE;
    if (eq_ci(val, "cross"))    return POPN_BTN_CROSS;
    if (eq_ci(val, "square"))   return POPN_BTN_SQUARE;
    if (eq_ci(val, "triangle")) return POPN_BTN_TRIANGLE;
    if (eq_ci(val, "l"))        return POPN_BTN_L;
    if (eq_ci(val, "r"))        return POPN_BTN_R;
    if (eq_ci(val, "start"))    return POPN_BTN_START;
    if (eq_ci(val, "select"))   return POPN_BTN_SELECT;
    *ok = 0;
    return 0;
}

static const char *psp_btn_name(uint32_t bit) {
    switch (bit) {
    case 0:                 return "none";
    case POPN_BTN_UP:       return "up";
    case POPN_BTN_DOWN:     return "down";
    case POPN_BTN_LEFT:     return "left";
    case POPN_BTN_RIGHT:    return "right";
    case POPN_BTN_CIRCLE:   return "circle";
    case POPN_BTN_CROSS:    return "cross";
    case POPN_BTN_SQUARE:   return "square";
    case POPN_BTN_TRIANGLE: return "triangle";
    case POPN_BTN_L:        return "l";
    case POPN_BTN_R:        return "r";
    case POPN_BTN_START:    return "start";
    case POPN_BTN_SELECT:   return "select";
    default:                return "custom";
    }
}

static int parse_key_scancode(const char *val) {
    if (!val || !*val || eq_ci(val, "none")) return 0;
    /* Try scancode name first, then key name (works even before SDL_Init(VIDEO) for A-Z/Return). */
    SDL_Scancode sc = SDL_GetScancodeFromName(val);
    if (sc != SDL_SCANCODE_UNKNOWN) return (int)sc;
    SDL_Keycode kc = SDL_GetKeyFromName(val);
    if (kc != SDLK_UNKNOWN) {
        sc = SDL_GetScancodeFromKey(kc);
        if (sc != SDL_SCANCODE_UNKNOWN) return (int)sc;
    }
    /* Fallback for single ASCII letters before video init on headless tests */
    if (val[0] && !val[1]) {
        char c = (char)tolower((unsigned char)val[0]);
        if (c >= 'a' && c <= 'z') return (int)(SDL_SCANCODE_A + (c - 'a'));
        if (c >= '1' && c <= '9') return (int)(SDL_SCANCODE_1 + (c - '1'));
        if (c == '0') return (int)SDL_SCANCODE_0;
    }
    if (eq_ci(val, "return") || eq_ci(val, "enter")) return (int)SDL_SCANCODE_RETURN;
    if (eq_ci(val, "backspace")) return (int)SDL_SCANCODE_BACKSPACE;
    if (eq_ci(val, "space")) return (int)SDL_SCANCODE_SPACE;
    if (eq_ci(val, "tab")) return (int)SDL_SCANCODE_TAB;
    return -1;
}

static int parse_hid_bind(const char *val, popn_hid_bind *out) {
    out->kind = POPN_HID_NONE;
    out->index = 0;
    if (!val || !*val || eq_ci(val, "none")) return 1;
    if ((val[0] == 'b' || val[0] == 'B') && isdigit((unsigned char)val[1])) {
        char *end = NULL;
        long idx = strtol(val + 1, &end, 10);
        if (end && *end == '\0' && idx >= 0 && idx < 64) {
            out->kind = POPN_HID_BUTTON;
            out->index = (int)idx;
            return 1;
        }
        return 0;
    }
    if (eq_ci(val, "hat_up"))    { out->kind = POPN_HID_HAT_UP; return 1; }
    if (eq_ci(val, "hat_down"))  { out->kind = POPN_HID_HAT_DOWN; return 1; }
    if (eq_ci(val, "hat_left"))  { out->kind = POPN_HID_HAT_LEFT; return 1; }
    if (eq_ci(val, "hat_right")) { out->kind = POPN_HID_HAT_RIGHT; return 1; }
    if ((val[0] == 'a' || val[0] == 'A') && strncmp(val, "axis", 4) == 0 && isdigit((unsigned char)val[4])) {
        char *end = NULL;
        long idx = strtol(val + 4, &end, 10);
        if (end && idx >= 0 && idx < 8) {
            if (strcmp(end, "-") == 0) { out->kind = POPN_HID_AXIS_NEG; out->index = (int)idx; return 1; }
            if (strcmp(end, "+") == 0) { out->kind = POPN_HID_AXIS_POS; out->index = (int)idx; return 1; }
        }
    }
    return 0;
}

static void fmt_hid_bind(popn_hid_bind b, char *buf, size_t n) {
    switch (b.kind) {
    case POPN_HID_NONE:      snprintf(buf, n, "none"); break;
    case POPN_HID_BUTTON:    snprintf(buf, n, "b%d", b.index); break;
    case POPN_HID_HAT_UP:    snprintf(buf, n, "hat_up"); break;
    case POPN_HID_HAT_DOWN:  snprintf(buf, n, "hat_down"); break;
    case POPN_HID_HAT_LEFT:  snprintf(buf, n, "hat_left"); break;
    case POPN_HID_HAT_RIGHT: snprintf(buf, n, "hat_right"); break;
    case POPN_HID_AXIS_NEG:  snprintf(buf, n, "axis%d-", b.index); break;
    case POPN_HID_AXIS_POS:  snprintf(buf, n, "axis%d+", b.index); break;
    }
}

static int parse_bool(const char *val, int *ok) {
    *ok = 1;
    if (eq_ci(val, "1") || eq_ci(val, "true") || eq_ci(val, "yes") || eq_ci(val, "on")) return 1;
    if (eq_ci(val, "0") || eq_ci(val, "false") || eq_ci(val, "no") || eq_ci(val, "off")) return 0;
    *ok = 0;
    return 0;
}

/* ---- Defaults & Config Parser ---------------------------------------------- */

void popn_input_default_config(popn_input_config *cfg) {
    memset(cfg, 0, sizeof *cfg);
    cfg->arcade_keyboard      = 1;
    cfg->arcade_hid           = 1;
    cfg->arcade_hid_auto      = 1;
    cfg->kbd_menu_arrows      = 1;
    cfg->kbd_trad_in_gameplay = 0;
    cfg->read_live_keyconfig  = 1;
    cfg->arcade_start_combo   = 0;

    /* User-requested keyboard layout: C F V G B H N J M */
    cfg->kbd_slots[POPN_SLOT_BTN1]   = SDL_SCANCODE_C;
    cfg->kbd_slots[POPN_SLOT_BTN2]   = SDL_SCANCODE_F;
    cfg->kbd_slots[POPN_SLOT_BTN3]   = SDL_SCANCODE_V;
    cfg->kbd_slots[POPN_SLOT_BTN4]   = SDL_SCANCODE_G;
    cfg->kbd_slots[POPN_SLOT_BTN5]   = SDL_SCANCODE_B;
    cfg->kbd_slots[POPN_SLOT_BTN6]   = SDL_SCANCODE_H;
    cfg->kbd_slots[POPN_SLOT_BTN7]   = SDL_SCANCODE_N;
    cfg->kbd_slots[POPN_SLOT_BTN8]   = SDL_SCANCODE_J;
    cfg->kbd_slots[POPN_SLOT_BTN9]   = SDL_SCANCODE_M;
    cfg->kbd_slots[POPN_SLOT_START]  = SDL_SCANCODE_RETURN;
    cfg->kbd_slots[POPN_SLOT_SELECT] = SDL_SCANCODE_BACKSPACE;

    /* Standard 9-button Pop'n ASC HID layout (DAO/Gamo2, YuanCon, Zero Delay, RP2040) */
    for (int i = 0; i < POPN_SLOT_COUNT; i++) {
        cfg->hid_slots[i].kind  = POPN_HID_BUTTON;
        cfg->hid_slots[i].index = i;
    }

    /* Pop'n Arcade cabinet menu navigation (verified against ULJM05959 Music Select) */
    cfg->menu_map[POPN_SLOT_BTN1]   = POPN_BTN_CROSS;    /* White L:  Cancel / Back */
    cfg->menu_map[POPN_SLOT_BTN2]   = POPN_BTN_L;        /* Yellow L: Folder / L */
    cfg->menu_map[POPN_SLOT_BTN3]   = POPN_BTN_LEFT;     /* Green L:  Horizontal Left */
    cfg->menu_map[POPN_SLOT_BTN4]   = POPN_BTN_UP;       /* Blue L:   Vertical Up */
    cfg->menu_map[POPN_SLOT_BTN5]   = POPN_BTN_CIRCLE;   /* Red:      Confirm / Play */
    cfg->menu_map[POPN_SLOT_BTN6]   = POPN_BTN_DOWN;     /* Blue R:   Vertical Down */
    cfg->menu_map[POPN_SLOT_BTN7]   = POPN_BTN_RIGHT;    /* Green R:  Horizontal Right */
    cfg->menu_map[POPN_SLOT_BTN8]   = POPN_BTN_R;        /* Yellow R: Folder / R */
    cfg->menu_map[POPN_SLOT_BTN9]   = POPN_BTN_TRIANGLE; /* White R:  Info / Sort toggle */
    cfg->menu_map[POPN_SLOT_START]  = POPN_BTN_START;    /* Start:    Hi-Speed / Options */
    cfg->menu_map[POPN_SLOT_SELECT] = POPN_BTN_SELECT;   /* Select:   Select */

    snprintf(cfg->device_match, sizeof cfg->device_match, "popn,pop'n,gamo2,djdao,dao,yuancon,asc");

    cfg->audio_offset_ms  = 0;
    cfg->visual_offset_ms = 0;
    cfg->key_trim_ms      = 0;
    cfg->master_volume    = 100;
    cfg->audio_buf_ms     = 16;
    cfg->vsync            = 1;
    cfg->display_mode     = 0;
    cfg->active_save_slot = 1;
}

int popn_input_load_config(popn_input_config *cfg, const char *path, int verbose) {
    popn_input_default_config(cfg);
    FILE *f = fopen(path, "r");
    if (!f) return -1;

    int bad = 0;
    char section[64] = "";
    char line[512];
    int lineno = 0;
    while (fgets(line, sizeof line, f)) {
        lineno++;
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        char *semi = strchr(line, ';');
        if (semi) *semi = '\0';
        trim_inplace(line);
        if (!line[0]) continue;

        if (line[0] == '[') {
            char *end = strchr(line, ']');
            if (end) {
                *end = '\0';
                snprintf(section, sizeof section, "%s", line + 1);
                trim_inplace(section);
                continue;
            }
            bad++;
            continue;
        }

        char *eq = strchr(line, '=');
        if (!eq) { bad++; continue; }
        *eq = '\0';
        char *k = line, *v = eq + 1;
        trim_inplace(k);
        trim_inplace(v);

        int ok = 1;
        if (section[0] == '\0' || eq_ci(section, "general")) {
            if (eq_ci(k, "arcade_keyboard"))          cfg->arcade_keyboard = parse_bool(v, &ok);
            else if (eq_ci(k, "arcade_hid"))          cfg->arcade_hid = parse_bool(v, &ok);
            else if (eq_ci(k, "arcade_hid_auto"))     cfg->arcade_hid_auto = parse_bool(v, &ok);
            else if (eq_ci(k, "kbd_menu_arrows"))     cfg->kbd_menu_arrows = parse_bool(v, &ok);
            else if (eq_ci(k, "kbd_trad_in_gameplay"))cfg->kbd_trad_in_gameplay = parse_bool(v, &ok);
            else if (eq_ci(k, "read_live_keyconfig")) cfg->read_live_keyconfig = parse_bool(v, &ok);
            else if (eq_ci(k, "arcade_start_combo"))  cfg->arcade_start_combo = parse_bool(v, &ok);
            else if (eq_ci(k, "arcade_device_match")) snprintf(cfg->device_match, sizeof cfg->device_match, "%s", v);
            else ok = 0;
        } else if (eq_ci(section, "arcade_keyboard")) {
            int matched = 0;
            for (int i = 0; i < POPN_SLOT_COUNT; i++) {
                if (eq_ci(k, k_slot_names[i])) {
                    int sc = parse_key_scancode(v);
                    if (sc < 0) ok = 0;
                    else cfg->kbd_slots[i] = sc;
                    matched = 1;
                    break;
                }
            }
            if (!matched) ok = 0;
        } else if (eq_ci(section, "arcade_hid")) {
            int matched = 0;
            for (int i = 0; i < POPN_SLOT_COUNT; i++) {
                if (eq_ci(k, k_slot_names[i])) {
                    ok = parse_hid_bind(v, &cfg->hid_slots[i]);
                    matched = 1;
                    break;
                }
            }
            if (!matched) ok = 0;
        } else if (eq_ci(section, "arcade_menu")) {
            int matched = 0;
            for (int i = 0; i < POPN_SLOT_COUNT; i++) {
                if (eq_ci(k, k_slot_names[i])) {
                    uint32_t bit = parse_psp_btn_name(v, &ok);
                    if (ok) cfg->menu_map[i] = bit;
                    matched = 1;
                    break;
                }
            }
            if (!matched) ok = 0;
        } else if (eq_ci(section, "sync")) {
            if (eq_ci(k, "audio_offset_ms"))       { int x = atoi(v); cfg->audio_offset_ms  = x < -150 ? -150 : x > 150 ? 150 : x; }
            else if (eq_ci(k, "visual_offset_ms")) { int x = atoi(v); cfg->visual_offset_ms = x < -150 ? -150 : x > 150 ? 150 : x; }
            else if (eq_ci(k, "key_trim_ms"))      { int x = atoi(v); cfg->key_trim_ms      = x < 0 ? 0 : x > 50 ? 50 : x; }
            else ok = 0;
        } else if (eq_ci(section, "audio")) {
            if (eq_ci(k, "master_volume"))         { int x = atoi(v); cfg->master_volume = x < 0 ? 0 : x > 100 ? 100 : x; }
            else if (eq_ci(k, "audio_buf_ms"))     { int x = atoi(v); cfg->audio_buf_ms  = (x == 10 || x == 16 || x == 32) ? x : 16; }
            else ok = 0;
        } else if (eq_ci(section, "video")) {
            if (eq_ci(k, "vsync"))                 cfg->vsync = parse_bool(v, &ok);
            else if (eq_ci(k, "display_mode"))     { int x = atoi(v); cfg->display_mode = x < 0 ? 0 : x > 2 ? 2 : x; }
            else ok = 0;
        } else if (eq_ci(section, "save")) {
            if (eq_ci(k, "active_slot"))           { int x = atoi(v); cfg->active_save_slot = x < 1 ? 1 : x > 5 ? 5 : x; }
            else ok = 0;
        } else {
            ok = 0;
        }

        if (!ok) {
            bad++;
            if (verbose) fprintf(stderr, "popn_input: invalid entry at %s:%d ([%s] %s=%s)\n", path, lineno, section, k, v);
        }
    }
    fclose(f);
    if (verbose) {
        fprintf(stdout, "popn2: loaded controls '%s' (arcade_kbd=%d arcade_hid=%d bad=%d)\n",
                path, cfg->arcade_keyboard, cfg->arcade_hid, bad);
    }
    return bad;
}

void popn_input_print_config(const popn_input_config *cfg, FILE *out) {
    fprintf(out, "Pop'n Dual-Input Configuration:\n");
    fprintf(out, "  arcade_keyboard=%d  arcade_hid=%d (auto=%d)  kbd_menu_arrows=%d  kbd_trad_in_gameplay=%d\n",
            cfg->arcade_keyboard, cfg->arcade_hid, cfg->arcade_hid_auto,
            cfg->kbd_menu_arrows, cfg->kbd_trad_in_gameplay);
    fprintf(out, "  arcade_device_match='%s'  arcade_start_combo=%d\n",
            cfg->device_match, cfg->arcade_start_combo);
    fprintf(out, "  Slot     Color      Kbd        HID        MenuAction   Gameplay9B\n");
    for (int i = 0; i < POPN_SLOT_COUNT; i++) {
        const char *kname = cfg->kbd_slots[i] ? SDL_GetScancodeName((SDL_Scancode)cfg->kbd_slots[i]) : "none";
        char hbuf[24];
        fmt_hid_bind(cfg->hid_slots[i], hbuf, sizeof hbuf);
        const char *gname = i < 9 ? psp_btn_name(k_default_lanes[i])
                                  : (i == POPN_SLOT_START ? "start" : "select");
        fprintf(out, "  %-8s %-9s  %-9s  %-9s  %-11s  %s\n",
                k_slot_names[i], k_slot_labels[i], kname && *kname ? kname : "none",
                hbuf, psp_btn_name(cfg->menu_map[i]), gname);
    }
}

/* ---- Guest RAM Readers (Safe on Window Thread) ----------------------------- */

static int safe_read32(uint32_t addr, uint32_t *out) {
    if (!addr || (addr & 3u)) return 0;
    const void *p = psp_mem_ptr(addr, 4);
    if (!p) return 0;
    uint32_t v;
    memcpy(&v, p, 4);
    *out = v;
    return 1;
}

static int safe_read8(uint32_t addr, uint8_t *out) {
    if (!addr) return 0;
    const void *p = psp_mem_ptr(addr, 1);
    if (!p) return 0;
    *out = *(const uint8_t *)p;
    return 1;
}

int popn_input_is_gameplay_active(void) {
    uint32_t scene = 0, vtable = 0, scene_state = 0;
    if (!safe_read32(POPN2_SCENE_PTR_ADDR, &scene) || !scene) return 0;
    if (!safe_read32(scene + POPN2_SCENE_VTABLE_OFF, &vtable)) return 0;

    int active = 0;
    uint32_t status_ptr = 0, pause_state = 0, rhythm_phase = 0;
    uint8_t quit_flag = 0;

    if (vtable == POPN2_RHYTHM_VTABLE) {
        if (safe_read32(scene, &scene_state) && scene_state == 4u) {
            /* Rhythm status block: *(scene + 260), fallback to *(0x00199230) + 736 */
            if (!safe_read32(scene + POPN2_RHYTHM_STATUS_OFF, &status_ptr) || !status_ptr) {
                uint32_t mgr = 0;
                if (safe_read32(POPN2_RHYTHM_MGR_PTR_ADDR, &mgr) && mgr) status_ptr = mgr + 736u;
            }
            if (status_ptr) {
                if (safe_read8(status_ptr + 0u, &quit_flag) &&
                    safe_read32(status_ptr + 4u, &pause_state) &&
                    safe_read32(status_ptr + 12u, &rhythm_phase)) {
                    /* Active unpaused gameplay: pause_state == 0, rhythm_phase != 0, quit_flag == 0 */
                    if (pause_state == 0u && rhythm_phase != 0u && quit_flag == 0u) {
                        active = 1;
                    }
                }
            }
        }
    }

    if (g_trace_scene < 0) {
        const char *env = getenv("POPN2_TRACE_SCENE");
        g_trace_scene = (env && *env && strcmp(env, "0") != 0) ? 1 : 0;
    }
    if (g_trace_scene) {
        static uint32_t last_vt, last_st, last_ps, last_ph;
        static int last_act = -1;
        if (vtable != last_vt || scene_state != last_st || pause_state != last_ps ||
            rhythm_phase != last_ph || active != last_act) {
            fprintf(stdout, "popn_scene: scene=0x%08X vt=0x%08X state=%u pause=%u phase=%u quit=%u => %s\n",
                    scene, vtable, scene_state, pause_state, rhythm_phase, (unsigned)quit_flag,
                    active ? "GAMEPLAY" : "MENU");
            last_vt = vtable; last_st = scene_state; last_ps = pause_state;
            last_ph = rhythm_phase; last_act = active;
        }
    }
    return active;
}

void popn_input_get_lane_masks(uint32_t out_masks[9]) {
    memcpy(out_masks, k_default_lanes, sizeof k_default_lanes);
    if (!g_cfg.read_live_keyconfig) return;

    uint32_t tbl_ptr = 0;
    if (!safe_read32(POPN2_KEYCFG_TBL_PTR_ADDR, &tbl_ptr) || !tbl_ptr) return;

    uint32_t tmp[9];
    for (int i = 0; i < 9; i++) {
        uint32_t m = 0;
        if (!safe_read32(tbl_ptr + (uint32_t)(i * 4), &m)) return;
        m &= 0xF3FFu;
        if (!m) return;
        /* If a lane accepts a dual mask like RIGHT|SQUARE (0x8020), pick SQUARE so D-pad RIGHT stays clean. */
        if ((m & POPN_BTN_SQUARE) && (m & POPN_BTN_RIGHT)) m = POPN_BTN_SQUARE;
        else m = m & (uint32_t)(-(int32_t)m); /* single lowest bit */
        tmp[i] = m;
    }
    memcpy(out_masks, tmp, sizeof tmp);
}

/* ---- Device Classification & HID Evaluation -------------------------------- */

int popn_input_classify_device(const popn_input_config *cfg,
                               const char *name, uint16_t vid, uint16_t pid,
                               int is_gamecontroller, int num_buttons) {
    if (!cfg || !cfg->arcade_hid) return 0;

    /* 1. Explicit match list (name substring or VID:PID hex) forces Arcade even if SDL calls it a GameController. */
    if (cfg->device_match[0]) {
        char vidpid[16];
        snprintf(vidpid, sizeof vidpid, "%04x:%04x", (unsigned)vid, (unsigned)pid);
        char buf[256];
        snprintf(buf, sizeof buf, "%s", cfg->device_match);
        char *p = buf;
        while (*p) {
            char *comma = strchr(p, ',');
            if (comma) *comma = '\0';
            trim_inplace(p);
            if (*p) {
                if (eq_ci(p, vidpid) || contains_ci(name, p)) return 1;
            }
            if (!comma) break;
            p = comma + 1;
        }
    }

    /* 2. Auto-detect: any raw HID joystick NOT in SDL's GameController database with >=9 buttons = Arcade. */
    if (cfg->arcade_hid_auto && !is_gamecontroller && num_buttons >= 9) return 1;

    return 0;
}

static int eval_hid_bind(const psp_raw_joy_state *j, popn_hid_bind b) {
    switch (b.kind) {
    case POPN_HID_NONE:
        return 0;
    case POPN_HID_BUTTON:
        if (b.index < 0 || b.index >= 64) return 0;
        if (b.index < 32) return (j->buttons_lo & (1u << b.index)) != 0;
        return (j->buttons_hi & (1u << (b.index - 32))) != 0;
    case POPN_HID_HAT_UP:    return (j->hat0 & SDL_HAT_UP) != 0;
    case POPN_HID_HAT_DOWN:  return (j->hat0 & SDL_HAT_DOWN) != 0;
    case POPN_HID_HAT_LEFT:  return (j->hat0 & SDL_HAT_LEFT) != 0;
    case POPN_HID_HAT_RIGHT: return (j->hat0 & SDL_HAT_RIGHT) != 0;
    case POPN_HID_AXIS_NEG:  return b.index >= 0 && b.index < 8 && j->axes[b.index] < -16000;
    case POPN_HID_AXIS_POS:  return b.index >= 0 && b.index < 8 && j->axes[b.index] > 16000;
    }
    return 0;
}

/* ---- Pure Unified Evaluation (Traditional + Arcade Kbd + Arcade HID) ------- */

uint32_t popn_input_eval_pure(
    const popn_input_config *cfg,
    const uint8_t *ks, int ks_len, int alt,
    const psp_raw_joy_state *joys, int njoys,
    uint32_t traditional_buttons, uint32_t kbd_buttons,
    int is_gameplay, const uint32_t lane_masks[9],
    int *state_prev_gameplay, uint32_t *state_masked_slots)
{
    uint32_t out = traditional_buttons;

    /* 1. Sample unified 11-slot Pop'n Arcade state (Keyboard CFVGBHNJM | Raw HID Joysticks). */
    uint32_t raw_slots = 0;

    if (cfg->arcade_keyboard && ks && ks_len > 0) {
        for (int i = 0; i < POPN_SLOT_COUNT; i++) {
            int sc = cfg->kbd_slots[i];
            if (sc > 0 && sc < ks_len && ks[sc]) {
                if (i == POPN_SLOT_START && alt &&
                    (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER)) {
                    continue; /* Alt+Enter toggles fullscreen, never START */
                }
                raw_slots |= (1u << i);
            }
        }
    }

    if (cfg->arcade_hid && joys && njoys > 0) {
        for (int j = 0; j < njoys; j++) {
            for (int i = 0; i < POPN_SLOT_COUNT; i++) {
                if (eval_hid_bind(&joys[j], cfg->hid_slots[i])) {
                    raw_slots |= (1u << i);
                }
            }
        }
    }

    /* Optional combo: White L + White R -> START (helpful on 9-btn ASCs without a dedicated START key) */
    if (cfg->arcade_start_combo &&
        (raw_slots & (1u << POPN_SLOT_BTN1)) &&
        (raw_slots & (1u << POPN_SLOT_BTN9))) {
        raw_slots |= (1u << POPN_SLOT_START);
    }

    /* 2. Anti-ghosting across Gameplay <-> Menu/Pause transitions:
     * any Arcade slot held across the flip stays suppressed until physically released. */
    uint32_t active_slots = raw_slots;
    if (state_prev_gameplay && state_masked_slots) {
        if (*state_prev_gameplay >= 0 && *state_prev_gameplay != is_gameplay) {
            *state_masked_slots = raw_slots;
        }
        *state_prev_gameplay = is_gameplay;
        *state_masked_slots &= raw_slots;
        active_slots &= ~(*state_masked_slots);
    }

    /* 3. Translate active Arcade slots according to Gameplay vs Menu/Pause context. */
    if (is_gameplay) {
        for (int i = 0; i < 9; i++) {
            if (active_slots & (1u << i)) out |= lane_masks[i];
        }
        if (active_slots & (1u << POPN_SLOT_START))  out |= POPN_BTN_START;
        if (active_slots & (1u << POPN_SLOT_SELECT)) out |= POPN_BTN_SELECT;

        if (!cfg->arcade_keyboard || cfg->kbd_trad_in_gameplay) {
            out |= kbd_buttons;
        } else {
            /* Keep START/SELECT from traditional keyboard even if Z/X/A/S/Q/W are muted in gameplay. */
            out |= (kbd_buttons & (POPN_BTN_START | POPN_BTN_SELECT));
        }
    } else {
        for (int i = 0; i < POPN_SLOT_COUNT; i++) {
            if (active_slots & (1u << i)) out |= cfg->menu_map[i];
        }
        /* Keep arrows/traditional keyboard in menus so 2D screens (Party/Name Entry/Music Select) work too. */
        if (!cfg->arcade_keyboard || cfg->kbd_menu_arrows) {
            out |= kbd_buttons;
        }
    }

    return out;
}

/* ---- Callbacks wired into refs/psprecomp/src/window.c ---------------------- */

static int cb_classify_joy(const char *name, uint16_t vid, uint16_t pid,
                           int is_gamecontroller, int num_buttons) {
    return popn_input_classify_device(&g_cfg, name, vid, pid, is_gamecontroller, num_buttons);
}

static popn_overlay_input_fn g_overlay_input_hook = NULL;

void popn_input_set_overlay_hook(popn_overlay_input_fn fn) {
    g_overlay_input_hook = fn;
}

void popn_input_get_config(popn_input_config *out) {
    if (out) *out = g_cfg;
}

void popn_input_update_config(const popn_input_config *in) {
    if (in) g_cfg = *in;
}

void popn_input_format_hid_bind(popn_hid_bind b, char *buf, size_t cap) {
    fmt_hid_bind(b, buf, cap);
}

const char *popn_input_psp_btn_name(uint32_t bit) {
    return psp_btn_name(bit);
}

int popn_input_save_config(const popn_input_config *cfg, const char *path) {
    if (!cfg || !path || !path[0]) return -1;
    FILE *f = fopen(path, "w");
    if (!f) return -1;

    fprintf(f, "# Pop'n Music Portable 2 (ULJM05959) - Configuracao Unificada de Controles e Overlay\n\n");
    fprintf(f, "[general]\n");
    fprintf(f, "arcade_keyboard = %d\n", cfg->arcade_keyboard);
    fprintf(f, "arcade_hid = %d\n", cfg->arcade_hid);
    fprintf(f, "arcade_hid_auto = %d\n", cfg->arcade_hid_auto);
    fprintf(f, "kbd_menu_arrows = %d\n", cfg->kbd_menu_arrows);
    fprintf(f, "kbd_trad_in_gameplay = %d\n", cfg->kbd_trad_in_gameplay);
    fprintf(f, "read_live_keyconfig = %d\n", cfg->read_live_keyconfig);
    fprintf(f, "arcade_start_combo = %d\n", cfg->arcade_start_combo);
    fprintf(f, "arcade_device_match = %s\n\n", cfg->device_match);

    fprintf(f, "[arcade_keyboard]\n");
    for (int i = 0; i < POPN_SLOT_COUNT; i++) {
        const char *kn = cfg->kbd_slots[i] > 0 ? SDL_GetScancodeName((SDL_Scancode)cfg->kbd_slots[i]) : "none";
        if (!kn || !kn[0]) kn = "none";
        fprintf(f, "%s = %s\n", k_slot_names[i], kn);
    }
    fprintf(f, "\n[arcade_hid]\n");
    for (int i = 0; i < POPN_SLOT_COUNT; i++) {
        char hb[32];
        fmt_hid_bind(cfg->hid_slots[i], hb, sizeof hb);
        fprintf(f, "%s = %s\n", k_slot_names[i], hb);
    }
    fprintf(f, "\n[arcade_menu]\n");
    for (int i = 0; i < POPN_SLOT_COUNT; i++) {
        fprintf(f, "%s = %s\n", k_slot_names[i], psp_btn_name(cfg->menu_map[i]));
    }
    fprintf(f, "\n[sync]\n");
    fprintf(f, "audio_offset_ms = %d\n", cfg->audio_offset_ms);
    fprintf(f, "visual_offset_ms = %d\n", cfg->visual_offset_ms);
    fprintf(f, "key_trim_ms = %d\n", cfg->key_trim_ms);
    fprintf(f, "\n[audio]\n");
    fprintf(f, "master_volume = %d\n", cfg->master_volume);
    fprintf(f, "audio_buf_ms = %d\n", cfg->audio_buf_ms);
    fprintf(f, "\n[video]\n");
    fprintf(f, "vsync = %d\n", cfg->vsync);
    fprintf(f, "display_mode = %d\n", cfg->display_mode);

    fprintf(f, "\n[save]\n");
    fprintf(f, "active_slot = %d\n", cfg->active_save_slot);

    fclose(f);
    return 0;
}

static void cb_input_hook(
    const uint8_t *ks, int ks_len, int alt,
    const psp_raw_joy_state *joys, int njoys,
    uint32_t traditional_buttons, uint32_t kbd_buttons,
    uint32_t *out_buttons, uint8_t *ax, uint8_t *ay, uint32_t *trig, int *moved)
{
    (void)ax; (void)ay; (void)trig; (void)moved;
    if (g_overlay_input_hook &&
        g_overlay_input_hook(ks, ks_len, joys, njoys, traditional_buttons, kbd_buttons)) {
        *out_buttons = 0;
        *ax = 128; *ay = 128; *trig = 0; *moved = 0;
        return;
    }
    popn_arcade_mode m = (popn_arcade_mode)atomic_load(&g_mode);
    int is_gameplay = (m == POPN_MODE_FORCE_GAMEPLAY) ? 1
                    : (m == POPN_MODE_FORCE_MENU)     ? 0
                    : popn_input_is_gameplay_active();

    uint32_t lanes[9];
    popn_input_get_lane_masks(lanes);

    *out_buttons = popn_input_eval_pure(
        &g_cfg, ks, ks_len, alt, joys, njoys,
        traditional_buttons, kbd_buttons,
        is_gameplay, lanes, &g_prev_gameplay, &g_masked_slots);
}

extern void psp_ge_trace_next_frame(const char *path);

static void cb_hotkey(int sdl_scancode) {
    if (sdl_scancode == SDL_SCANCODE_F9) {
        psp_ge_trace_next_frame("f9_ge_frame.txt");
        FILE *f = fopen("f9_scene.txt", "w");
        if (f) {
            uint32_t sc = psp_read32(POPN2_SCENE_PTR_ADDR);
            uint32_t vt = (sc >= 0x08000000u && sc < 0x0C000000u) ? psp_read32(sc + 40) : 0;
            uint32_t st = (sc >= 0x08000000u && sc < 0x0C000000u) ? psp_read32(sc + 0) : 0;
            fprintf(f, "scene=0x%08X vtable=0x%08X state=%u bad_mem=%llu\n",
                    sc, vt, st, (unsigned long long)psp_mem_bad_access);
            uint32_t g13 = 0x00132888u;
            uint32_t idx = psp_read32(g13 + 44);
            fprintf(f, "g13=0x%08X idx=%u a=%u b=%u\n", g13, idx,
                    idx < 4 ? psp_read32(g13 + 8 + idx * 4) : 0,
                    idx < 4 ? psp_read32(g13 + 24 + idx * 4) : 0);
            if (vt == 0x000F6D88u && sc >= 0x08000000u && sc < 0x0C000000u) {
                uint32_t mgr = psp_read32(sc + 44);
                uint32_t pc  = (mgr >= 0x08000000u && mgr < 0x0C000000u) ? psp_read32(mgr + 24) : 0;
                fprintf(f, "mgr=0x%08X party_ctrl=0x%08X\n", mgr, pc);
                if (pc >= 0x08000000u && pc < 0x0C000000u) {
                    union { uint32_t u; float f; } px, py, mw, mh, cx, cy, ox, oy, bx, by;
                    px.u = psp_read32(pc + 4); py.u = psp_read32(pc + 8);
                    mw.u = psp_read32(pc + 20); mh.u = psp_read32(pc + 24);
                    uint32_t pflags = psp_read32(pc + 32);
                    uint32_t bg = psp_read32(pc + 84);
                    uint32_t mo = psp_read32(pc + 88);
                    uint32_t p2 = psp_read32(pc + 92);
                    fprintf(f, "pc: flags=0x%08X pos=(%.2f,%.2f) map_wh=(%.2f,%.2f) bg=0x%08X map_obj=0x%08X p2=0x%08X\n",
                            pflags, px.f, py.f, mw.f, mh.f, bg, mo, p2);
                    if (bg >= 0x08000000u && bg < 0x0C000000u) {
                        bx.u = psp_read32(bg + 0); by.u = psp_read32(bg + 4);
                        fprintf(f, "bg: xy=(%.2f,%.2f) spr=0x%08X\n", bx.f, by.f, psp_read32(bg + 40));
                    }
                    if (mo >= 0x08000000u && mo < 0x0C000000u) {
                        uint32_t grid = psp_read32(mo + 0);
                        uint32_t mflags = psp_read32(mo + 10184);
                        uint32_t marc = psp_read32(mo + 10188);
                        cx.u = psp_read32(mo + 10216); cy.u = psp_read32(mo + 10220);
                        ox.u = psp_read32(mo + 10240); oy.u = psp_read32(mo + 10244);
                        fprintf(f, "mo: grid=0x%08X flags=0x%08X map_arc=0x%08X cam=(%.2f,%.2f) org=(%.2f,%.2f)\n",
                                grid, mflags, marc, cx.f, cy.f, ox.f, oy.f);
                        if (grid >= 0x08000000u && grid < 0x0C000000u) {
                            fprintf(f, "grid hdr: 0x%08X w=%u h=%u\n",
                                    psp_read32(grid + 0), psp_read16(grid + 4), psp_read16(grid + 6));
                        }
                        int nonz = 0;
                        for (int ty = 0; ty < 12; ty++) {
                            for (int tx = 0; tx < 13; tx++) {
                                uint32_t cell = mo + (uint32_t)(ty * 208 + tx * 16);
                                if (psp_read32(cell + 8) || psp_read32(cell + 12)) nonz++;
                            }
                        }
                        fprintf(f, "mo: active_tile_sprites=%d\n", nonz);
                    }
                }
            }
            fclose(f);
        }
    }
    if (sdl_scancode == SDL_SCANCODE_F6) {
        popn_arcade_mode cur = (popn_arcade_mode)atomic_load(&g_mode);
        popn_arcade_mode nxt = (popn_arcade_mode)((cur + 1) % 3);
        atomic_store(&g_mode, (int)nxt);
        const char *label = nxt == POPN_MODE_AUTO ? "AUTO (Gameplay/Menu)"
                          : nxt == POPN_MODE_FORCE_GAMEPLAY ? "FORCE GAMEPLAY (9B)"
                          : "FORCE MENU (Arcade Nav)";
        fprintf(stdout, "popn_input: F6 mode override -> %s\n", label);
    }
}

popn_arcade_mode popn_input_get_mode(void) { return (popn_arcade_mode)atomic_load(&g_mode); }
void popn_input_set_mode(popn_arcade_mode mode) { atomic_store(&g_mode, (int)mode); }

void popn_input_install(const popn_input_config *cfg) {
    g_cfg = *cfg;
    g_prev_gameplay = -1;
    g_masked_slots = 0;
    psp_window_set_joy_classifier(cb_classify_joy);
    psp_window_set_input_hook(cb_input_hook);
    psp_window_set_hotkey_callback(cb_hotkey);
}

/* ---- Controller Listing & Live HID Button Monitor -------------------------- */

int popn_input_list_controllers(const popn_input_config *cfg, int monitor_seconds) {
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "popn2: SDL_Init(JOYSTICK) failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_JoystickUpdate();
    int n = SDL_NumJoysticks();
    fprintf(stdout, "Connected controllers/joysticks: %d\n", n);
    SDL_Joystick *opened[16] = { NULL };
    int nopen = 0;
    for (int i = 0; i < n; i++) {
        int is_gc = SDL_IsGameController(i) ? 1 : 0;
        SDL_Joystick *j = SDL_JoystickOpen(i);
        if (!j) continue;
        const char *nm = SDL_JoystickName(j);
        uint16_t vid = SDL_JoystickGetVendor(j), pid = SDL_JoystickGetProduct(j);
        int nb = SDL_JoystickNumButtons(j), na = SDL_JoystickNumAxes(j), nh = SDL_JoystickNumHats(j);
        int is_arc = popn_input_classify_device(cfg, nm ? nm : "", vid, pid, is_gc, nb);
        fprintf(stdout, "  [%d] '%s'  vid=%04x pid=%04x  btns=%d axes=%d hats=%d  SDL_GC=%d  => %s\n",
                i, nm ? nm : "?", vid, pid, nb, na, nh, is_gc,
                is_arc ? "ARCADE HID" : (is_gc ? "TRADITIONAL PAD" : "IGNORED (add to arcade_device_match)"));
        if (nopen < 16) opened[nopen++] = j;
        else SDL_JoystickClose(j);
    }

    if (monitor_seconds > 0 && nopen > 0) {
        fprintf(stdout, "Monitoring raw HID presses for %d seconds (press each button on your arcade controller)...\n",
                monitor_seconds);
        Uint32 t0 = SDL_GetTicks();
        uint64_t prev_mask[16] = { 0 };
        uint8_t prev_hat[16] = { 0 };
        while (SDL_GetTicks() - t0 < (Uint32)(monitor_seconds * 1000)) {
            SDL_JoystickUpdate();
            for (int k = 0; k < nopen; k++) {
                uint64_t m = 0;
                int nb = SDL_JoystickNumButtons(opened[k]);
                if (nb > 64) nb = 64;
                for (int b = 0; b < nb; b++)
                    if (SDL_JoystickGetButton(opened[k], b)) m |= (1ull << b);
                uint8_t h = SDL_JoystickNumHats(opened[k]) > 0 ? SDL_JoystickGetHat(opened[k], 0) : 0;
                uint64_t diff = m & ~prev_mask[k];
                for (int b = 0; b < nb; b++) {
                    if (diff & (1ull << b)) {
                        fprintf(stdout, "  [dev %d '%s'] PRESSED button: b%d\n", k, SDL_JoystickName(opened[k]), b);
                    }
                }
                if (h != prev_hat[k] && h != 0) {
                    fprintf(stdout, "  [dev %d '%s'] HAT0: 0x%02X (%s%s%s%s)\n", k, SDL_JoystickName(opened[k]), h,
                            (h & SDL_HAT_UP) ? "hat_up " : "",
                            (h & SDL_HAT_DOWN) ? "hat_down " : "",
                            (h & SDL_HAT_LEFT) ? "hat_left " : "",
                            (h & SDL_HAT_RIGHT) ? "hat_right " : "");
                }
                prev_mask[k] = m;
                prev_hat[k] = h;
            }
            SDL_Delay(5);
        }
    }

    for (int k = 0; k < nopen; k++) SDL_JoystickClose(opened[k]);
    SDL_Quit();
    return 0;
}

/* ---- Comprehensive Automated Self-Tests (--test-controls) ------------------ */

#define T_CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__); fails++; } \
    else { passes++; } \
} while (0)

int popn_input_run_self_tests(const char *config_path) {
    int passes = 0, fails = 0;
    popn_input_config cfg;
    if (config_path && *config_path) {
        int bad = popn_input_load_config(&cfg, config_path, 1);
        T_CHECK(bad == 0, "controls.cfg parsed cleanly with 0 invalid entries");
    } else {
        popn_input_default_config(&cfg);
    }

    uint8_t ks[SDL_NUM_SCANCODES];
    int prev_gp = -1;
    uint32_t masked = 0;

    /* Test 1: Keyboard CFVGBHNJM in Gameplay -> exact 9 lanes + full 9-button chord (zero SOCD)! */
    const int kbd9[9] = {
        SDL_SCANCODE_C, SDL_SCANCODE_F, SDL_SCANCODE_V, SDL_SCANCODE_G, SDL_SCANCODE_B,
        SDL_SCANCODE_H, SDL_SCANCODE_N, SDL_SCANCODE_J, SDL_SCANCODE_M
    };
    for (int i = 0; i < 9; i++) {
        memset(ks, 0, sizeof ks);
        ks[kbd9[i]] = 1;
        prev_gp = 1; masked = 0;
        uint32_t b = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, NULL, 0,
                                          0, 0, 1, k_default_lanes, &prev_gp, &masked);
        T_CHECK(b == k_default_lanes[i], "CFVGBHNJM individual lane matches 9B/7B/5B bitmask");
    }
    memset(ks, 0, sizeof ks);
    for (int i = 0; i < 9; i++) ks[kbd9[i]] = 1;
    prev_gp = 1; masked = 0;
    uint32_t chord9 = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, NULL, 0,
                                           0, 0, 1, k_default_lanes, &prev_gp, &masked);
    uint32_t expect_all9 = POPN_BTN_LEFT | POPN_BTN_L | POPN_BTN_DOWN | POPN_BTN_UP |
                           POPN_BTN_SQUARE | POPN_BTN_TRIANGLE | POPN_BTN_CROSS | POPN_BTN_R | POPN_BTN_CIRCLE;
    T_CHECK(chord9 == expect_all9, "All 9 simultaneous keys (CFVGBHNJM) pass through with zero SOCD");

    /* Test 2: Keyboard fat-finger protection in Gameplay (Z/X/A/S muted when arcade_keyboard=1) */
    memset(ks, 0, sizeof ks);
    prev_gp = 1; masked = 0;
    uint32_t muted = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, NULL, 0,
                                          0, POPN_BTN_CIRCLE | POPN_BTN_CROSS | POPN_BTN_START,
                                          1, k_default_lanes, &prev_gp, &masked);
    T_CHECK(muted == POPN_BTN_START, "Traditional Z/X muted in gameplay while START stays active");

    /* Test 3: Keyboard Arcade Menu Navigation (Red=Confirm, Blues=Up/Down, Greens=Left/Right, Yellows=L/R, WhiteL=Back, WhiteR=Tri) */
    const uint32_t expect_menu[9] = {
        POPN_BTN_CROSS, POPN_BTN_L, POPN_BTN_LEFT, POPN_BTN_UP, POPN_BTN_CIRCLE,
        POPN_BTN_DOWN, POPN_BTN_RIGHT, POPN_BTN_R, POPN_BTN_TRIANGLE
    };
    for (int i = 0; i < 9; i++) {
        memset(ks, 0, sizeof ks);
        ks[kbd9[i]] = 1;
        prev_gp = 0; masked = 0;
        uint32_t b = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, NULL, 0,
                                          0, 0, 0, k_default_lanes, &prev_gp, &masked);
        T_CHECK(b == expect_menu[i], "CFVGBHNJM maps to Pop'n Arcade cabinet navigation in Menus");
    }

    /* Test 4: Menu helper arrows work in parallel with CFVGBHNJM in Menus */
    memset(ks, 0, sizeof ks);
    prev_gp = 0; masked = 0;
    uint32_t arrows = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, NULL, 0,
                                           0, POPN_BTN_DOWN | POPN_BTN_SQUARE,
                                           0, k_default_lanes, &prev_gp, &masked);
    T_CHECK(arrows == (POPN_BTN_DOWN | POPN_BTN_SQUARE), "Traditional keyboard arrows/A work in parallel in Menus");

    /* Test 5: Raw HID Arcade Joystick (b0..b10) works in BOTH Gameplay AND Menus! */
    psp_raw_joy_state asc;
    memset(&asc, 0, sizeof asc);
    snprintf(asc.name, sizeof asc.name, "DAO Pop'n Music ASC");
    asc.num_buttons = 11;
    asc.buttons_lo = (1u << 4); /* Red button (b4) */
    prev_gp = 0; masked = 0;
    uint32_t hid_menu_red = popn_input_eval_pure(&cfg, NULL, 0, 0, &asc, 1,
                                                 0, 0, 0, k_default_lanes, &prev_gp, &masked);
    T_CHECK(hid_menu_red == POPN_BTN_CIRCLE, "HID Arcade Red (b4) confirms (CIRCLE) in Menus");
    prev_gp = 1; masked = 0;
    uint32_t hid_gp_red = popn_input_eval_pure(&cfg, NULL, 0, 0, &asc, 1,
                                               0, 0, 1, k_default_lanes, &prev_gp, &masked);
    T_CHECK(hid_gp_red == POPN_BTN_SQUARE, "HID Arcade Red (b4) hits Lane 5 (SQUARE) in Gameplay");

    /* Test 6: Simultaneous Traditional Gamepad + HID Arcade + Keyboard */
    asc.buttons_lo = (1u << 2); /* Green L (b2) -> LEFT in menu, DOWN in gameplay */
    memset(ks, 0, sizeof ks);
    ks[SDL_SCANCODE_B] = 1;     /* Red on keyboard -> CIRCLE in menu, SQUARE in gameplay */
    prev_gp = 0; masked = 0;
    uint32_t sim_menu = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, &asc, 1,
                                             POPN_BTN_TRIANGLE /* trad pad */, 0,
                                             0, k_default_lanes, &prev_gp, &masked);
    T_CHECK(sim_menu == (POPN_BTN_TRIANGLE | POPN_BTN_LEFT | POPN_BTN_CIRCLE),
            "Simultaneous Traditional Pad + HID Arcade + Keyboard merge cleanly in Menus");

    /* Test 7: Anti-ghosting across Menu -> Gameplay and Gameplay -> Pause transitions */
    memset(ks, 0, sizeof ks);
    ks[SDL_SCANCODE_B] = 1; /* Holding Red while confirming song */
    prev_gp = 0; masked = 0;
    uint32_t before_tr = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, NULL, 0,
                                              0, 0, 0, k_default_lanes, &prev_gp, &masked);
    T_CHECK(before_tr == POPN_BTN_CIRCLE, "Pre-transition Red = CIRCLE in Menu");
    uint32_t after_tr = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, NULL, 0,
                                             0, 0, 1, k_default_lanes, &prev_gp, &masked);
    T_CHECK(after_tr == 0, "Anti-ghosting suppresses held Red across Menu->Gameplay flip");
    ks[SDL_SCANCODE_B] = 0; /* Release */
    (void)popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, NULL, 0,
                               0, 0, 1, k_default_lanes, &prev_gp, &masked);
    ks[SDL_SCANCODE_B] = 1; /* Fresh press in gameplay */
    uint32_t fresh_gp = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, NULL, 0,
                                             0, 0, 1, k_default_lanes, &prev_gp, &masked);
    T_CHECK(fresh_gp == POPN_BTN_SQUARE, "Fresh Red press in Gameplay fires Lane 5 after release");

    /* Test 8: Device classifier distinguishes Traditional Xbox/PS vs Raw HID / Named ASC */
    T_CHECK(popn_input_classify_device(&cfg, "Xbox Series X Controller", 0x045e, 0x0b12, 1, 16) == 0,
            "Xbox controller classified as Traditional Gamepad");
    T_CHECK(popn_input_classify_device(&cfg, "DualSense Wireless Controller", 0x054c, 0x0ce6, 1, 18) == 0,
            "PS5 DualSense classified as Traditional Gamepad");
    T_CHECK(popn_input_classify_device(&cfg, "Generic USB Joystick", 0x0079, 0x0006, 0, 12) == 1,
            "Generic 12-button raw HID joystick auto-classified as Arcade HID");
    T_CHECK(popn_input_classify_device(&cfg, "DJDAO Pop'n Controller", 0x1ccf, 0x1004, 1, 11) == 1,
            "Named Pop'n ASC forced to Arcade HID even when SDL_IsGameController=1");

    /* Test 9: Custom RAM Key Config table override */
    uint32_t custom_lanes[9] = {
        POPN_BTN_CIRCLE, POPN_BTN_R, POPN_BTN_CROSS, POPN_BTN_TRIANGLE, POPN_BTN_RIGHT,
        POPN_BTN_UP, POPN_BTN_DOWN, POPN_BTN_L, POPN_BTN_LEFT
    };
    memset(ks, 0, sizeof ks);
    ks[SDL_SCANCODE_C] = 1; /* Lane 1 */
    prev_gp = 1; masked = 0;
    uint32_t cust = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 0, NULL, 0,
                                         0, 0, 1, custom_lanes, &prev_gp, &masked);
    T_CHECK(cust == POPN_BTN_CIRCLE, "Custom in-game Key Config lane table honored seamlessly");

    /* Test 10: Alt+Enter does not leak START */
    memset(ks, 0, sizeof ks);
    ks[SDL_SCANCODE_RETURN] = 1;
    prev_gp = 1; masked = 0;
    uint32_t alt_ret = popn_input_eval_pure(&cfg, ks, SDL_NUM_SCANCODES, 1, NULL, 0,
                                            0, 0, 1, k_default_lanes, &prev_gp, &masked);
    T_CHECK(alt_ret == 0, "Alt+Enter does not trigger START");

    popn_input_print_config(&cfg, stdout);
    fprintf(stdout, "\npopn_input self-tests: %d passed, %d failed\n", passes, fails);
    return fails == 0 ? 0 : 1;
}
