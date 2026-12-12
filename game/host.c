/* popn2-game -- minimal native Windows x64 host for Pop'n Music Portable 2 (ULJM05959).
 *
 * Faithful 1x MVP: no visual mods/upscaling, configurable keyboard via keymap.txt.
 */

#include <psprecomp/audio_hist.h>
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/log.h>
#include <psprecomp/mem.h>
#include <psprecomp/module.h>
#include <psprecomp/render.h>
#include <psprecomp/window.h>

#include "popn_input.h"
#include "popn_overlay.h"
#include "popn_save.h"

#include <SDL.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#  include <direct.h>
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  include <process.h>
#endif

void psp_recomp_register(void); /* work/gen/popn2_register.c */
void popn2_hle_register(void);  /* game/hle_popn2.c */

#define MODULE_SPAN 0x03000000u

static int is_file(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static void host_mkdir(const char *p) {
#ifdef _WIN32
    _mkdir(p);
#else
    mkdir(p, 0755);
#endif
}

/* Directory containing the running executable (forward slashes, no trailing slash). */
static void get_exe_dir(char *out, size_t cap) {
    out[0] = '\0';
#ifdef _WIN32
    DWORD n = GetModuleFileNameA(NULL, out, (DWORD)cap);
    if (n == 0 || n >= cap) { out[0] = '\0'; return; }
    for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
    char *slash = strrchr(out, '/');
    if (slash) *slash = '\0';
#endif
}

static int resolve_data_dir(const char *explicit_dir, char *out, size_t cap) {
    char try_elf[1200];
    if (explicit_dir && *explicit_dir) {
        snprintf(try_elf, sizeof try_elf, "%s/module/eboot.elf", explicit_dir);
        if (is_file(try_elf)) { snprintf(out, cap, "%s", explicit_dir); return 1; }
    }
    char exe_dir[1024];
    get_exe_dir(exe_dir, sizeof exe_dir);
    const char *rel_cands[] = { "work/data", "data", "../work/data", "../../work/data", NULL };
    for (int i = 0; rel_cands[i]; i++) {
        snprintf(try_elf, sizeof try_elf, "%s/module/eboot.elf", rel_cands[i]);
        if (is_file(try_elf)) { snprintf(out, cap, "%s", rel_cands[i]); return 1; }
    }
    if (exe_dir[0]) {
        for (int i = 0; rel_cands[i]; i++) {
            snprintf(try_elf, sizeof try_elf, "%s/%s/module/eboot.elf", exe_dir, rel_cands[i]);
            if (is_file(try_elf)) { snprintf(out, cap, "%s/%s", exe_dir, rel_cands[i]); return 1; }
        }
    }
    return 0;
}

static int resolve_config_file(const char *explicit_path, const char *filename, char *out, size_t cap) {
    if (explicit_path && *explicit_path && is_file(explicit_path)) {
        snprintf(out, cap, "%s", explicit_path);
        return 1;
    }
    char exe_dir[1024];
    get_exe_dir(exe_dir, sizeof exe_dir);
    char rel1[256], rel2[256];
    snprintf(rel1, sizeof rel1, "%s", filename);
    snprintf(rel2, sizeof rel2, "../../%s", filename);
    const char *cands[] = { rel1, rel2, NULL };
    for (int i = 0; cands[i]; i++) {
        if (is_file(cands[i])) { snprintf(out, cap, "%s", cands[i]); return 1; }
        if (exe_dir[0]) {
            char tmp[1200];
            snprintf(tmp, sizeof tmp, "%s/%s", exe_dir, cands[i]);
            if (is_file(tmp)) { snprintf(out, cap, "%s", tmp); return 1; }
        }
    }
    return 0;
}

static int resolve_keymap_path(const char *explicit_path, char *out, size_t cap) {
    return resolve_config_file(explicit_path, "keymap.txt", out, cap);
}

static int resolve_controls_path(const char *explicit_path, char *out, size_t cap) {
    return resolve_config_file(explicit_path, "controls.cfg", out, cap);
}

/* Parse keymap.txt (lines of `action=key`, ignoring `#` comments and blanks)
 * into a comma-separated spec for psp_window_set_keymap().
 * Returns number of refused entries (>=0), or -1 if file could not be opened. */
static int load_keymap_file(const char *path, int verbose) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char spec[2048];
    size_t pos = 0;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        while (*s && isspace((unsigned char)*s)) s++;
        if (!*s || *s == '#' || *s == ';') continue;
        char *hash = strchr(s, '#');
        if (hash) *hash = '\0';
        size_t n = strlen(s);
        while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
        if (!n) continue;
        if (pos > 0 && pos + 1 < sizeof spec) spec[pos++] = ',';
        if (pos + n < sizeof spec) {
            memcpy(spec + pos, s, n);
            pos += n;
        }
    }
    fclose(f);
    spec[pos] = '\0';
    int bad = psp_window_set_keymap(spec);
    if (verbose) {
        fprintf(stdout, "popn2: loaded keymap '%s' (refused=%d)\n", path, bad);
    }
    return bad;
}

static void print_active_keymap(FILE *out) {
    char name[64];
    fprintf(out, "Active keyboard mapping:\n");
    for (int i = 0; ; i++) {
        const char *act = psp_window_action_name(i);
        if (!act) break;
        psp_window_key_name(act, name, sizeof name);
        fprintf(out, "  %-14s = %s\n", act, name);
    }
}

/* Optional wall-clock watchdog so bring-up runs never hang forever. */
static unsigned g_watchdog_sec;
#ifdef _WIN32
static unsigned __stdcall watchdog_thread(void *arg) {
    (void)arg;
    Sleep(g_watchdog_sec * 1000u);
    fprintf(stderr, "\npopn2: watchdog timeout (%u s) -- printing diagnostics and exiting\n", g_watchdog_sec);
    fprintf(stderr, "  vblanks=%llu fb=0x%08X ge_cmds=%llu ge_verts=%llu bad_mem=%llu unimpl_hle=%llu\n",
            (unsigned long long)psp_display_vblanks(),
            psp_display_framebuffer(),
            (unsigned long long)psp_ge_command_count(),
            (unsigned long long)psp_ge_vertex_count(),
            (unsigned long long)psp_mem_bad_access,
            (unsigned long long)psp_hle_unimplemented_calls());
    psp_hle_dump_counts(stderr, 30);
    psp_threadman_dump(stderr);
    fflush(stderr);
    _exit(124);
}
#endif

static void log_fatal(const char *msg) {
    fprintf(stderr, "%s\n", msg);
    char exe_dir[1024], log_path[1200];
    get_exe_dir(exe_dir, sizeof exe_dir);
    if (exe_dir[0]) snprintf(log_path, sizeof log_path, "%s/popn2_error.log", exe_dir);
    else snprintf(log_path, sizeof log_path, "popn2_error.log");
    FILE *f = fopen(log_path, "w");
    if (f) { fprintf(f, "%s\n", msg); fclose(f); }
}

static void print_help(const char *argv0) {
    printf(
        "Pop'n Music Portable 2 (ULJM05959) - Native Windows x64 Recomp MVP\n"
        "Usage: %s [options]\n"
        "  --data <dir>          Data folder with disc/, module/eboot.elf, ms/ (default: auto-detected)\n"
        "  --keymap <file>       Traditional/menu keyboard config file (default: auto-detected keymap.txt)\n"
        "  --controls <file>     Unified Arcade+HID controls config (default: auto-detected controls.cfg)\n"
        "  --scale <1..4>        Window scale multiplier (default: 2 -> 960x544; internal stays 1x)\n"
        "  --renderer <name>     vulkan | software | null (default: vulkan, fallback: software)\n"
        "  --frames <N>          Stop after N vblanks (bring-up / automated testing)\n"
        "  --capture <out.ppm>   Save framebuffer PPM when --frames is reached\n"
        "  --timeout <sec>       Watchdog timeout in seconds (0 = disabled)\n"
        "  --test-keymap <file>  Validate keymap file with SDL2 and exit\n"
        "  --test-controls       Run automated dual-input (Traditional + Arcade + HID) self-tests\n"
        "  --test-overlay        Run automated In-Game Overlay self-tests\n"
        "  --list-controllers    List connected Traditional & Arcade HID controllers and exit\n"
        "  --monitor-hid <sec>   List controllers and print live raw HID button presses for N seconds\n"
        "  --help                Show this help\n",
        argv0
    );
}

int main(int argc, char **argv) {
    const char *data_arg    = NULL;
    const char *keymap_arg  = NULL;
    const char *controls_arg = NULL;
    const char *renderer    = "vulkan";
    const char *capture     = NULL;
    const char *test_km     = NULL;
    int test_controls       = 0;
    int test_overlay        = 0;
    int list_ctrls          = 0;
    int monitor_hid_sec     = 0;
    int scale               = 2;
    int max_frames          = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            print_help(argv[0]);
            return 0;
        } else if (!strcmp(argv[i], "--data") && i + 1 < argc) {
            data_arg = argv[++i];
        } else if (!strcmp(argv[i], "--keymap") && i + 1 < argc) {
            keymap_arg = argv[++i];
        } else if (!strcmp(argv[i], "--controls") && i + 1 < argc) {
            controls_arg = argv[++i];
        } else if (!strcmp(argv[i], "--scale") && i + 1 < argc) {
            scale = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--renderer") && i + 1 < argc) {
            renderer = argv[++i];
        } else if (!strcmp(argv[i], "--frames") && i + 1 < argc) {
            max_frames = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--capture") && i + 1 < argc) {
            capture = argv[++i];
        } else if (!strcmp(argv[i], "--timeout") && i + 1 < argc) {
            g_watchdog_sec = (unsigned)atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--test-keymap") && i + 1 < argc) {
            test_km = argv[++i];
        } else if (!strcmp(argv[i], "--test-controls")) {
            test_controls = 1;
        } else if (!strcmp(argv[i], "--test-overlay")) {
            test_overlay = 1;
        } else if (!strcmp(argv[i], "--list-controllers")) {
            list_ctrls = 1;
        } else if (!strcmp(argv[i], "--monitor-hid") && i + 1 < argc) {
            list_ctrls = 1;
            monitor_hid_sec = atoi(argv[++i]);
        } else {
            fprintf(stderr, "popn2: unknown option '%s' (use --help)\n", argv[i]);
            return 2;
        }
    }

    if (test_controls) {
        char ctrl_path[1200] = "";
        int found = resolve_controls_path(controls_arg, ctrl_path, sizeof ctrl_path);
        return popn_input_run_self_tests(found ? ctrl_path : NULL);
    }

    if (test_overlay) {
        return popn_overlay_run_self_tests();
    }

    if (list_ctrls) {
        popn_input_config ctrl_cfg;
        char ctrl_path[1200] = "";
        if (resolve_controls_path(controls_arg, ctrl_path, sizeof ctrl_path)) {
            popn_input_load_config(&ctrl_cfg, ctrl_path, 1);
        } else {
            popn_input_default_config(&ctrl_cfg);
        }
        return popn_input_list_controllers(&ctrl_cfg, monitor_hid_sec);
    }

    if (test_km) {
        SDL_SetMainReady();
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            fprintf(stderr, "popn2: SDL_Init failed: %s\n", SDL_GetError());
            return 1;
        }
        int bad = load_keymap_file(test_km, 1);
        if (bad < 0) {
            fprintf(stderr, "popn2: cannot open keymap file '%s'\n", test_km);
            SDL_Quit();
            return 1;
        }
        print_active_keymap(stdout);
        SDL_Quit();
        return bad == 0 ? 0 : 1;
    }

    char data_dir[1024], elf_path[1200], ms_path[1200], keymap_path[1200];
    if (!resolve_data_dir(data_arg, data_dir, sizeof data_dir)) {
        log_fatal("popn2: could not locate module/eboot.elf (tried work/data, data, ../../work/data)");
        return 1;
    }
    snprintf(elf_path, sizeof elf_path, "%s/module/eboot.elf", data_dir);
    snprintf(ms_path, sizeof ms_path, "%s/ms", data_dir);
    host_mkdir(ms_path);

    if (scale < 1) scale = 1;
    if (scale > 4) scale = 4;

    if (g_watchdog_sec > 0) {
#ifdef _WIN32
        _beginthreadex(NULL, 0, watchdog_thread, NULL, 0, NULL);
#endif
    }

    if (psp_mem_init() != 0) {
        log_fatal("popn2: psp_mem_init failed");
        return 1;
    }
    psp_module mod;
    if (psp_module_load(elf_path, MODULE_SPAN, &mod) != 0) {
        log_fatal("popn2: psp_module_load failed");
        return 1;
    }
    psp_cpu_reset();
    psp_hle_init();
    popn2_hle_register();
    psp_io_set_root(data_dir);
    psp_recomp_register();

    {
        const char *ww = getenv("POPN2_WATCH_W");
        if (ww && *ww) psp_mem_watch_write((uint32_t)strtoul(ww, NULL, 0));
    }

    /* Faithful 1x internal rendering for MVP */
    psp_render_scale = 1;
    psp_render_aa = 1;
    if (psp_render_select(renderer) != 0) {
        fprintf(stderr, "popn2: unknown renderer '%s', falling back to software\n", renderer);
        psp_render_select("software");
    }

    /* Load unified Pop'n Arcade + HID controls BEFORE psp_window_start() so the
     * joystick classifier is active when SDL enumerates connected controllers. */
    char active_ctrl_path[1200] = "controls.cfg";
    {
        popn_input_config ctrl_cfg;
        char ctrl_path[1200] = "";
        if (resolve_controls_path(controls_arg, ctrl_path, sizeof ctrl_path)) {
            snprintf(active_ctrl_path, sizeof active_ctrl_path, "%s", ctrl_path);
            int bad = popn_input_load_config(&ctrl_cfg, ctrl_path, 1);
            if (bad > 0) {
                fprintf(stderr, "popn2: warning: %d invalid entries in %s\n", bad, ctrl_path);
            }
        } else {
            popn_input_default_config(&ctrl_cfg);
            fprintf(stdout, "popn2: no controls.cfg found, using built-in Arcade defaults (CFVGBHNJM + HID)\n");
        }
        /* Apply saved WASAPI buffer & VSync defaults if user didn't override via env */
        if (!getenv("EMOTIONALSENSE_AUDIO_BUF_MS") && ctrl_cfg.audio_buf_ms > 0) {
            char b[32]; snprintf(b, sizeof b, "EMOTIONALSENSE_AUDIO_BUF_MS=%d", ctrl_cfg.audio_buf_ms);
            _putenv(b);
        }
        if (!getenv("EMOTIONALSENSE_VSYNC")) {
            _putenv(ctrl_cfg.vsync ? "EMOTIONALSENSE_VSYNC=1" : "EMOTIONALSENSE_VSYNC=0");
        }
        popn_input_install(&ctrl_cfg);
        popn_save_init(data_dir, ctrl_cfg.active_save_slot);
    }

    if (psp_window_start("Pop'n Music Portable 2 (ULJM05959)", scale) != 0) {
        fprintf(stderr, "popn2: psp_window_start failed\n");
        return 1;
    }

    popn_overlay_init(active_ctrl_path);

    /* Apply keymap AFTER psp_window_start() so Windows SDL2 keyboard tables are initialized! */
    if (resolve_keymap_path(keymap_arg, keymap_path, sizeof keymap_path)) {
        int bad = load_keymap_file(keymap_path, 1);
        if (bad > 0) {
            fprintf(stderr, "popn2: warning: %d invalid/reserved entries in %s\n", bad, keymap_path);
        }
    } else {
        fprintf(stdout, "popn2: no keymap.txt found, using built-in defaults\n");
    }

    psp_ge_set_async(1);
    if (psp_render_current()->init(480, 272) != 0) {
        fprintf(stderr, "popn2: renderer '%s' init failed, falling back to software\n", psp_render_current()->name);
        psp_render_select("software");
        psp_render_current()->init(480, 272);
    }

    fprintf(stdout, "popn2: loaded module 0x%08X..0x%08X entry=0x%08X gp=0x%08X ctors=%d renderer=%s\n",
            mod.base, mod.mem_end, mod.entry, mod.gp, mod.nctors, psp_render_current()->name);

    uint32_t start_rc = psp_module_start(&mod);
    fprintf(stdout, "popn2: module_start returned 0x%08X (threads created=%llu started=%llu)\n",
            start_rc,
            (unsigned long long)psp_threadman_created(),
            (unsigned long long)psp_threadman_started());

    while (!psp_window_closed() && !psp_exit_requested()) {
        int esc_n = psp_window_take_escape();
        while (esc_n-- > 0) {
            popn_overlay_on_escape();
        }
        psp_threadman_yield();
        if (max_frames > 0 && psp_display_vblanks() >= (uint64_t)max_frames) {
            if (capture) {
                int rc = psp_display_capture(capture);
                fprintf(stdout, "popn2: captured frame %llu -> %s (rc=%d)\n",
                        (unsigned long long)psp_display_vblanks(), capture, rc);
            }
            break;
        }
    }

    fprintf(stdout, "popn2: shutdown summary: vblanks=%llu fb=0x%08X ge_cmds=%llu ge_verts=%llu bad_mem=%llu unimpl_hle=%llu\n",
            (unsigned long long)psp_display_vblanks(),
            psp_display_framebuffer(),
            (unsigned long long)psp_ge_command_count(),
            (unsigned long long)psp_ge_vertex_count(),
            (unsigned long long)psp_mem_bad_access,
            (unsigned long long)psp_hle_unimplemented_calls());
    psprecomp_audio_report();
    psp_ge_dump_stats(stdout);
    psp_hle_dump_counts(stdout, 30);
    fflush(stdout);

    if (popn_overlay_restart_requested()) {
#ifdef _WIN32
        char exe_path[1024] = "";
        if (GetModuleFileNameA(NULL, exe_path, (DWORD)sizeof exe_path) > 0) {
            STARTUPINFOA si;
            PROCESS_INFORMATION pi;
            memset(&si, 0, sizeof si);
            memset(&pi, 0, sizeof pi);
            si.cb = sizeof si;
            char cmdline[2048];
            snprintf(cmdline, sizeof cmdline, "%s", GetCommandLineA());
            if (CreateProcessA(exe_path, cmdline, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        }
#else
        execv(argv[0], argv);
#endif
    }
    _exit(0);
}
