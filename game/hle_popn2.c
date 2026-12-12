/* popn2 -- additional HLE firmware implementations for Pop'n Music Portable 2 (ULJM05959). */

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/log.h>
#include <psprecomp/mem.h>
#include <psprecomp/render.h>

#include "at3_dec.h"
#include "popn_save.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#  include <direct.h>
#else
#  include <sys/stat.h>
#endif

static void hle_ok(void) { psp_ret(SCE_KERNEL_ERROR_OK); }
static void hle_ret_neg(void) { psp_ret(0x80000001u); }

static int trace_enabled(const char *env_name) {
    const char *v = getenv(env_name);
    return v && *v && strcmp(v, "0") != 0;
}

/* ---- Kernel_Library (memcpy / memset / LwMutex) -------------------------- */

static void hle_KernelMemset(void) {
    uint32_t dst = psp_arg(0);
    uint8_t  val = (uint8_t)psp_arg(1);
    uint32_t len = psp_arg(2);
    void *p = len ? psp_mem_ptr(dst, len) : NULL;
    if (p) {
        memset(p, val, len);
        psp_mem_note_write(dst, len);
    } else {
        for (uint32_t i = 0; i < len; i++) psp_write8(dst + i, val);
    }
    psp_ret(dst);
}

static void hle_KernelMemcpy(void) {
    uint32_t dst = psp_arg(0), src = psp_arg(1), len = psp_arg(2);
    void *dp = len ? psp_mem_ptr(dst, len) : NULL;
    const void *sp = len ? psp_mem_ptr(src, len) : NULL;
    if (dp && sp) {
        memmove(dp, sp, len);
        psp_mem_note_write(dst, len);
    } else {
        for (uint32_t i = 0; i < len; i++) psp_write8(dst + i, psp_read8(src + i));
    }
    psp_ret(dst);
}

#define MAX_LWMUTEX 128
typedef struct {
    int      used;
    uint32_t workarea;
    uint32_t attr;
    uint32_t owner;
    int32_t  count;
} popn_lwmutex;

static popn_lwmutex g_lwm[MAX_LWMUTEX];

static popn_lwmutex *find_lwm(uint32_t wa) {
    if (!wa) return NULL;
    for (int i = 0; i < MAX_LWMUTEX; i++) {
        if (g_lwm[i].used && g_lwm[i].workarea == wa) return &g_lwm[i];
    }
    return NULL;
}

static void hle_CreateLwMutex(void) {
    /* sceKernelCreateLwMutex(workarea, name, attr, initCount, option) */
    uint32_t wa = psp_arg(0);
    uint32_t attr = psp_arg(2);
    int32_t  init_cnt = (int32_t)psp_arg(3);
    if (!wa) { psp_ret(SCE_KERNEL_ERROR_ILLEGAL_ADDR); return; }
    popn_lwmutex *m = find_lwm(wa);
    if (!m) {
        for (int i = 0; i < MAX_LWMUTEX; i++) {
            if (!g_lwm[i].used) { m = &g_lwm[i]; break; }
        }
    }
    if (!m) { psp_ret(SCE_KERNEL_ERROR_NO_MEMORY); return; }
    m->used = 1;
    m->workarea = wa;
    m->attr = attr;
    m->count = init_cnt;
    m->owner = init_cnt > 0 ? psp_threadman_current_uid() : 0;
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_DeleteLwMutex(void) {
    popn_lwmutex *m = find_lwm(psp_arg(0));
    if (m) memset(m, 0, sizeof *m);
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_LockLwMutex(void) {
    /* sceKernelLockLwMutex(workarea, count, timeout) */
    uint32_t wa = psp_arg(0);
    int32_t  n  = (int32_t)psp_arg(1);
    if (n <= 0) n = 1;
    popn_lwmutex *m = find_lwm(wa);
    if (!m) { psp_ret(SCE_KERNEL_ERROR_OK); return; }
    uint32_t me = psp_threadman_current_uid();
    int spins = 0;
    while (m->count > 0 && m->owner != me) {
        psp_threadman_yield();
        if (++spins > 5000) {
            psp_ret(SCE_KERNEL_ERROR_WAIT_TIMEOUT);
            return;
        }
    }
    m->owner = me;
    m->count += n;
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_TryLockLwMutex(void) {
    uint32_t wa = psp_arg(0);
    int32_t  n  = (int32_t)psp_arg(1);
    if (n <= 0) n = 1;
    popn_lwmutex *m = find_lwm(wa);
    if (!m) { psp_ret(SCE_KERNEL_ERROR_OK); return; }
    uint32_t me = psp_threadman_current_uid();
    if (m->count > 0 && m->owner != me) {
        psp_ret(0x800201C6u); /* SCE_KERNEL_ERROR_LWMUTEX_LOCKED */
        return;
    }
    m->owner = me;
    m->count += n;
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_UnlockLwMutex(void) {
    uint32_t wa = psp_arg(0);
    int32_t  n  = (int32_t)psp_arg(1);
    if (n <= 0) n = 1;
    popn_lwmutex *m = find_lwm(wa);
    if (m && m->count > 0) {
        m->count -= n;
        if (m->count <= 0) {
            m->count = 0;
            m->owner = 0;
        }
    }
    psp_ret(SCE_KERNEL_ERROR_OK);
}

/* ---- ThreadManForUser (FPL: fixed-size memory pools) --------------------- */

#define MAX_FPLS 64
#define MAX_FPL_BLOCKS 1024

typedef struct {
    int      used;
    uint32_t uid;
    uint32_t base;
    uint32_t block_size;
    uint32_t nblocks;
    uint8_t *bitmap;
} popn_fpl;

static popn_fpl g_fpls[MAX_FPLS];
static uint32_t g_next_fpl_uid = 0x05000001u;

static popn_fpl *find_fpl(uint32_t uid) {
    for (int i = 0; i < MAX_FPLS; i++) {
        if (g_fpls[i].used && g_fpls[i].uid == uid) return &g_fpls[i];
    }
    return NULL;
}

static void hle_CreateFpl(void) {
    /* sceKernelCreateFpl(name, part, attr, blockSize, blocks, opt) */
    uint32_t attr = psp_arg(2);
    uint32_t bsz  = psp_arg(3);
    uint32_t nblk = psp_arg(4);
    if (!bsz || !nblk) { psp_ret(SCE_KERNEL_ERROR_ILLEGAL_ARGUMENT); return; }
    uint32_t aligned = (bsz + 15u) & ~15u;
    uint64_t total = (uint64_t)aligned * (uint64_t)nblk;
    if (total > 0x02000000ull) { psp_ret(SCE_KERNEL_ERROR_NO_MEMORY); return; }
    for (int i = 0; i < MAX_FPLS; i++) {
        if (g_fpls[i].used) continue;
        uint32_t base = psp_sysmem_alloc((uint32_t)total, (attr & 0x4000u) != 0);
        if (!base) { psp_ret(SCE_KERNEL_ERROR_NO_MEMORY); return; }
        uint8_t *bm = (uint8_t *)calloc(nblk, 1);
        if (!bm) { psp_sysmem_release(base); psp_ret(SCE_KERNEL_ERROR_NO_MEMORY); return; }
        g_fpls[i].used = 1;
        g_fpls[i].uid = g_next_fpl_uid++;
        g_fpls[i].base = base;
        g_fpls[i].block_size = aligned;
        g_fpls[i].nblocks = nblk;
        g_fpls[i].bitmap = bm;
        psp_ret(g_fpls[i].uid);
        return;
    }
    psp_ret(SCE_KERNEL_ERROR_NO_MEMORY);
}

static void hle_DeleteFpl(void) {
    popn_fpl *f = find_fpl(psp_arg(0));
    if (!f) { psp_ret(SCE_KERNEL_ERROR_UNKNOWN_UID); return; }
    psp_sysmem_release(f->base);
    free(f->bitmap);
    memset(f, 0, sizeof *f);
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_AllocateFpl(void) {
    /* sceKernelAllocateFpl(uid, data_ptr, timeout) */
    popn_fpl *f = find_fpl(psp_arg(0));
    uint32_t out_ptr = psp_arg(1);
    if (!f) { psp_ret(SCE_KERNEL_ERROR_UNKNOWN_UID); return; }
    for (uint32_t i = 0; i < f->nblocks; i++) {
        if (!f->bitmap[i]) {
            f->bitmap[i] = 1;
            uint32_t addr = f->base + i * f->block_size;
            if (out_ptr) psp_write32(out_ptr, addr);
            psp_ret(SCE_KERNEL_ERROR_OK);
            return;
        }
    }
    psp_ret(SCE_KERNEL_ERROR_NO_MEMORY);
}

static void hle_FreeFpl(void) {
    /* sceKernelFreeFpl(uid, data) */
    popn_fpl *f = find_fpl(psp_arg(0));
    uint32_t addr = psp_arg(1);
    if (!f) { psp_ret(SCE_KERNEL_ERROR_UNKNOWN_UID); return; }
    if (addr >= f->base) {
        uint32_t off = addr - f->base;
        uint32_t idx = off / f->block_size;
        if (idx < f->nblocks && off == idx * f->block_size) {
            f->bitmap[idx] = 0;
            psp_ret(SCE_KERNEL_ERROR_OK);
            return;
        }
    }
    psp_ret(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
}

/* ---- sceUmdUser ---------------------------------------------------------- */

#define PSP_UMD_PRESENT  0x02u
#define PSP_UMD_READABLE 0x10u
#define PSP_UMD_READY    0x20u

static void hle_UmdActivate(void) { psp_ret(SCE_KERNEL_ERROR_OK); }
static void hle_UmdCheckMedium(void) { psp_ret(1u); }
static void hle_UmdGetDriveStat(void) {
    psp_ret(PSP_UMD_PRESENT | PSP_UMD_READABLE | PSP_UMD_READY);
}
static void hle_UmdRegisterUMDCallBack(void) {
    uint32_t cbid = psp_arg(0);
    if (cbid) psp_callback_notify(cbid, PSP_UMD_PRESENT | PSP_UMD_READABLE | PSP_UMD_READY);
    psp_ret(SCE_KERNEL_ERROR_OK);
}

/* ---- sceDisplay extras --------------------------------------------------- */

static void hle_DisplayGetFramePerSec(void) {
    psp_cpu.f[0] = 59.94006f;
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_DisplayWaitVblankStart(void) {
    /* Forward to psprecomp's sceDisplayWaitVblankStartCB (0x46F186C3). */
    psp_hle_call(0x46F186C3u);
}

static void hle_DisplayGetVcount(void) {
    psp_ret((uint32_t)psp_display_vblanks());
}

/* ---- sceRtc -------------------------------------------------------------- */

static int64_t g_rtc_base_sec;

static void fill_psp_time(uint32_t ptr, int local) {
    if (!ptr) return;
    if (!g_rtc_base_sec) g_rtc_base_sec = (int64_t)time(NULL);
    uint64_t elapsed_us = psp_clock_us();
    time_t now = (time_t)(g_rtc_base_sec + (int64_t)(elapsed_us / 1000000ULL));
    uint32_t us = (uint32_t)(elapsed_us % 1000000ULL);
    struct tm t;
#ifdef _WIN32
    if (local) localtime_s(&t, &now); else gmtime_s(&t, &now);
#else
    if (local) localtime_r(&now, &t); else gmtime_r(&now, &t);
#endif
    psp_write16(ptr + 0,  (uint16_t)(t.tm_year + 1900));
    psp_write16(ptr + 2,  (uint16_t)(t.tm_mon + 1));
    psp_write16(ptr + 4,  (uint16_t)t.tm_mday);
    psp_write16(ptr + 6,  (uint16_t)t.tm_hour);
    psp_write16(ptr + 8,  (uint16_t)t.tm_min);
    psp_write16(ptr + 10, (uint16_t)t.tm_sec);
    psp_write32(ptr + 12, us);
}

static void hle_RtcGetCurrentClock(void) {
    fill_psp_time(psp_arg(0), 0);
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_RtcGetCurrentClockLocalTime(void) {
    fill_psp_time(psp_arg(0), 1);
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_RtcGetTick(void) {
    /* sceRtcGetTick(const ScePspDateTime *date, u64 *tick) */
    uint32_t dt_ptr = psp_arg(0);
    uint32_t out_ptr = psp_arg(1);
    if (!dt_ptr || !out_ptr) { psp_ret(SCE_KERNEL_ERROR_ILLEGAL_ADDR); return; }
    int y = (int)psp_read16(dt_ptr + 0);
    int m = (int)psp_read16(dt_ptr + 2);
    int d = (int)psp_read16(dt_ptr + 4);
    int hh = (int)psp_read16(dt_ptr + 6);
    int mm = (int)psp_read16(dt_ptr + 8);
    int ss = (int)psp_read16(dt_ptr + 10);
    uint32_t us = psp_read32(dt_ptr + 12);
    /* Days since 0001-01-01 (Gregorian proleptic) */
    if (m <= 2) { y--; m += 12; }
    int64_t days = 365LL * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d - 307;
    if (days < 0) days = 0;
    uint64_t secs = (uint64_t)days * 86400ULL + (uint64_t)hh * 3600ULL + (uint64_t)mm * 60ULL + (uint64_t)ss;
    uint64_t tick = secs * 1000000ULL + (uint64_t)us;
    psp_write32(out_ptr + 0, (uint32_t)(tick & 0xFFFFFFFFu));
    psp_write32(out_ptr + 4, (uint32_t)(tick >> 32));
    psp_ret(SCE_KERNEL_ERROR_OK);
}

/* ---- sceUtility (Savedata / MsgDialog / Install / OSK / Netconf) --------- */

static uint32_t g_savedata_status;
static uint32_t g_msgdialog_status;
static uint32_t g_install_status;
static uint32_t g_osk_status;
static uint32_t g_netconf_status;

#define SD_MODE      0x30
#define SD_GAMENAME  0x3C
#define SD_SAVENAME  0x4C
#define SD_FILENAME  0x64
#define SD_BUF       0x74
#define SD_BUFSIZE   0x78
#define SD_DATASIZE  0x7C

static void host_mkdir_one(const char *p) {
#ifdef _WIN32
    _mkdir(p);
#else
    mkdir(p, 0755);
#endif
}

static void savedata_mkdirs(const char *dir) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", dir);
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        host_mkdir_one(tmp);
        *p = '/';
    }
    host_mkdir_one(tmp);
}

static int savedata_write(const char *path, const void *data, uint32_t size) {
    char dir[512];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; savedata_mkdirs(dir); }
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(data, 1, size, f);
    fclose(f);
    return n == size ? 0 : -1;
}

static int savedata_read(const char *path, void *buf, uint32_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return (int)n;
}

static void hle_UtilityGetSystemParamInt(void) {
    uint32_t id = psp_arg(0), out = psp_arg(1);
    uint32_t val = 0;
    if (id == 8) val = 0; /* PSP_SYSTEMPARAM_ID_INT_LANGUAGE: 0 = Japanese */
    if (id == 9) val = 0; /* PSP_SYSTEMPARAM_ID_INT_BUTTON_PREFERENCE: 0 = Circle confirm */
    if (out) psp_write32(out, val);
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_SavedataInitStart(void) {
    uint32_t params = psp_arg(0);
    if (params) {
        uint32_t mode = psp_read32(params + SD_MODE);
        char game[16] = {0}, save[24] = {0}, file[16] = {0}, path[512];
        psp_str(params + SD_GAMENAME, game, sizeof game);
        psp_str(params + SD_SAVENAME, save, sizeof save);
        psp_str(params + SD_FILENAME, file, sizeof file);
        /* On PSP, saveName "<>" means no slot suffix (directory is just gameName). */
        const char *save_sfx = (!strcmp(save, "<>")) ? "" : save;
        uint32_t res = 0;
        char dir[64], esc[192];
        snprintf(dir, sizeof dir, "%s%s", game, save_sfx);
        psp_io_escape_name(dir, esc, sizeof esc);
        snprintf(path, sizeof path, "%s/ms/PSP/SAVEDATA/%s/%s", psp_io_root(), esc, file[0] ? file : "DATA.BIN");
        if (trace_enabled("POPN2_TRACE_UTIL"))
            psp_log("util: SavedataInitStart mode=%u game='%s' save='%s' file='%s' path=%s bufSize=%u dataSize=%u\n",
                    mode, game, save, file, path,
                    psp_read32(params + SD_BUFSIZE), psp_read32(params + SD_DATASIZE));

        if (mode == 1 || mode == 3 || mode == 5 ||
            mode == 12 || mode == 13 || mode == 17 || mode == 18) {
            /* AUTOSAVE / SAVE / LISTSAVE / MAKEDATASECURE(12) / MAKEDATA(13) / WRITEDATA(SECURE) */
            uint32_t buf = psp_read32(params + SD_BUF);
            uint32_t len = psp_read32(params + SD_DATASIZE);
            void *p = len ? psp_mem_ptr(buf, len) : NULL;
            if (p && len == POPN_SAVE_SIZE && strcmp(file, "POP2DAT") == 0) {
                popn_save_on_game_write((uint8_t *)p, len);
                psp_mem_note_write(buf, len);
            }
            if (!p || savedata_write(path, p, len) != 0) {
                res = (mode >= 12) ? 0x80110321u : 0x80110381u;
            } else if (trace_enabled("POPN2_TRACE_UTIL")) {
                psp_log("util: Savedata WROTE %u bytes -> %s\n", len, path);
            }
        } else if (mode == 0 || mode == 2 || mode == 4 ||
                   mode == 14 || mode == 15 || mode == 16) {
            /* AUTOLOAD / LOAD / LISTLOAD / READDATASECURE(15) / READDATA(14,16) */
            uint32_t buf = psp_read32(params + SD_BUF);
            uint32_t cap = psp_read32(params + SD_BUFSIZE);
            void *p = cap ? psp_mem_ptr(buf, cap) : NULL;
            int n = p ? savedata_read(path, p, cap) : -1;
            if (n >= 0) {
                if (p && (uint32_t)n == POPN_SAVE_SIZE && strcmp(file, "POP2DAT") == 0) {
                    if (popn_save_ensure_party_maps((uint8_t *)p, (size_t)n, psp_io_root()) == 1) {
                        savedata_write(path, p, (uint32_t)n);
                    }
                }
                if (p) psp_mem_note_write(buf, (uint32_t)n);
                psp_write32(params + SD_DATASIZE, (uint32_t)n);
                if (trace_enabled("POPN2_TRACE_UTIL"))
                    psp_log("util: Savedata READ %d bytes <- %s\n", n, path);
            } else {
                /* 0x80110327 = RW_NO_DATA (for READDATA/READDATASECURE), 0x80110307 = LOAD_NO_DATA */
                res = (mode >= 14) ? 0x80110327u : 0x80110307u;
                if (trace_enabled("POPN2_TRACE_UTIL"))
                    psp_log("util: Savedata NO DATA (res=0x%08X) for %s\n", res, path);
            }
        } else if (mode == 6 || mode == 8 || mode == 9 ||
                   mode == 19 || mode == 20) {
            /* LISTDELETE / AUTODELETE / SINGLEDELETE / ERASE variants */
            remove(path);
        } else if (mode == 7 || mode == 21 || mode == 22) {
            /* SIZES(7) / GETSIZE(21,22): report plenty of free Memory Stick space */
            uint32_t ms_free = psp_read32(params + 0x5CC);
            if (ms_free) {
                psp_write32(ms_free + 0, 32768);   /* clusterSize */
                psp_write32(ms_free + 4, 16384);   /* freeClusters */
                psp_write32(ms_free + 8, 524288);  /* freeSizeKB */
                const char *s = "512 MB";
                for (int i = 0; s[i]; i++) psp_write8(ms_free + 12 + (uint32_t)i, (uint8_t)s[i]);
                psp_write8(ms_free + 12 + 6, 0);
            }
            uint32_t ms_data = psp_read32(params + 0x5D0);
            if (ms_data) {
                FILE *f = fopen(path, "rb");
                if (f) {
                    fseek(f, 0, SEEK_END);
                    long fsz = ftell(f);
                    fclose(f);
                    uint32_t kb = (uint32_t)((fsz + 1023) / 1024);
                    psp_write32(ms_data + 0, (kb + 31) / 32);
                    psp_write32(ms_data + 4, kb);
                    psp_write32(ms_data + 16, kb);
                } else {
                    psp_write32(ms_data + 0, 0);
                    psp_write32(ms_data + 4, 0);
                }
            }
        }
        psp_write32(params + 44, res);
    }
    g_savedata_status = 2;
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_SavedataUpdate(void) {
    if (g_savedata_status == 2) g_savedata_status = 3;
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_SavedataShutdownStart(void) { g_savedata_status = 4; psp_ret(SCE_KERNEL_ERROR_OK); }
static void hle_SavedataGetStatus(void) {
    uint32_t s = g_savedata_status;
    if (s == 4) g_savedata_status = 0;
    psp_ret(s);
}

static void hle_MsgDialogInitStart(void) {
    uint32_t params = psp_arg(0);
    if (params) {
        psp_write32(params + 44, 0);
        uint32_t opts = psp_read32(params + 0x23C);
        /* SceUtilityMsgDialogParams.buttonPressed (+0x240):
         * 1 = YES1, 2 = NO.
         * Respect PSP_UTILITY_MSGDIALOG_OPTION_DEFAULT_NO (0x100):
         * dialogs with DEFAULT_NO (e.g. options=0x111 "Continue without saving?")
         * return NO (2), while normal YES/NO dialogs (e.g. options=0x11 "Create new savedata?")
         * return YES1 (1) so MSICON/MapInit.arc initializes all 6 Party Mode maps! */
        uint32_t btn = (opts & 0x100u) ? 2u : 1u;
        psp_write32(params + 0x240, btn);
    }
    g_msgdialog_status = 2;
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_MsgDialogUpdate(void) {
    if (g_msgdialog_status == 2) g_msgdialog_status = 3;
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_MsgDialogShutdownStart(void) { g_msgdialog_status = 4; psp_ret(SCE_KERNEL_ERROR_OK); }
static void hle_MsgDialogAbort(void) { g_msgdialog_status = 3; psp_ret(SCE_KERNEL_ERROR_OK); }
static void hle_MsgDialogGetStatus(void) {
    uint32_t s = g_msgdialog_status;
    if (s == 4) g_msgdialog_status = 0;
    psp_ret(s);
}

static void hle_InstallInitStart(void) {
    uint32_t params = psp_arg(0);
    if (params) psp_write32(params + 44, 0);
    g_install_status = 2;
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_InstallUpdate(void) {
    if (g_install_status == 2) g_install_status = 3;
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_InstallShutdownStart(void) { g_install_status = 4; psp_ret(SCE_KERNEL_ERROR_OK); }
static void hle_InstallGetStatus(void) {
    uint32_t s = g_install_status;
    if (s == 4) g_install_status = 0;
    psp_ret(s);
}

static void hle_OskInitStart(void) {
    /* Fill default UTF-16 player name "POPN" in the first SceUtilityOskData entry. */
    uint32_t params = psp_arg(0);
    if (params) {
        psp_write32(params + 44, 0);
        uint32_t data_cnt = psp_read32(params + 0x30);
        uint32_t data_ptr = psp_read32(params + 0x34);
        if (data_cnt > 0 && data_ptr) {
            uint32_t outtext = psp_read32(data_ptr + 0x28);
            int32_t  outlen  = (int32_t)psp_read32(data_ptr + 0x24);
            if (outtext && outlen >= 5) {
                const uint16_t def[] = { 'P', 'O', 'P', 'N', 0 };
                for (int i = 0; i < 5; i++) psp_write16(outtext + (uint32_t)i * 2, def[i]);
            }
            psp_write32(data_ptr + 0x2C, 2); /* PSP_UTILITY_OSK_RESULT_CHANGED */
        }
    }
    g_osk_status = 2;
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_OskUpdate(void) {
    if (g_osk_status == 2) g_osk_status = 3;
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_OskShutdownStart(void) { g_osk_status = 4; psp_ret(SCE_KERNEL_ERROR_OK); }
static void hle_OskGetStatus(void) {
    uint32_t s = g_osk_status;
    if (s == 4) g_osk_status = 0;
    psp_ret(s);
}

static void hle_NetconfInitStart(void) {
    uint32_t params = psp_arg(0);
    if (params) psp_write32(params + 44, 0x80110601u);
    g_netconf_status = 2;
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_NetconfUpdate(void) {
    if (g_netconf_status == 2) g_netconf_status = 3;
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_NetconfShutdownStart(void) { g_netconf_status = 4; psp_ret(SCE_KERNEL_ERROR_OK); }
static void hle_NetconfGetStatus(void) {
    uint32_t s = g_netconf_status;
    if (s == 4) g_netconf_status = 0;
    psp_ret(s);
}

/* ---- sceAtrac3plus ------------------------------------------------------- */

#define MAX_ATRAC_IDS 8
#define AT3_FRAME_SAMPLES 2048

typedef struct {
    int      used;
    uint32_t buf;
    uint32_t buf_size;
    uint8_t *file;
    uint32_t file_size;
    uint32_t filled;
    uint32_t data_off;
    uint32_t data_size;
    uint32_t align;
    int      channels;
    uint32_t total_frames;
    uint32_t total_samples;   /* playable sample count from 'fact' */
    uint32_t raw_start;       /* raw FFmpeg decoded sample index for playable sample 0 */
    uint32_t raw_end;         /* inclusive last playable raw FFmpeg sample index */
    int      has_loop;
    uint32_t loop_start;      /* raw FFmpeg sample index of loop start */
    uint32_t loop_end;        /* inclusive raw FFmpeg sample index of loop end */
    uint32_t cur_raw;         /* next raw FFmpeg sample index to emit */
    int      finished;
    int      loop_num;
    at3_dec *dec;
    int      dec_frame;       /* next frame index expected sequentially by dec, or -1 */
    int      cache_frame;     /* frame index currently stored in cache_pcm, or -1 */
    int      cache_len;       /* valid sample frames in cache_pcm */
    int16_t  cache_pcm[AT3_FRAME_SAMPLES * 2];
} popn_atrac;

static popn_atrac g_atrac[MAX_ATRAC_IDS];

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }

static void atrac_free(popn_atrac *a) {
    at3_close(a->dec);
    free(a->file);
    memset(a, 0, sizeof *a);
}

static popn_atrac *atrac_arg(void) {
    int id = (int)psp_arg(0);
    return (id >= 0 && id < MAX_ATRAC_IDS && g_atrac[id].used) ? &g_atrac[id] : NULL;
}

static void hle_AtracSetDataAndGetID(void) {
    uint32_t buf  = psp_arg(0);
    uint32_t size = psp_arg(1);
    const uint8_t *src = size >= 12 ? (const uint8_t *)psp_mem_ptr(buf, size) : NULL;
    if (!src || memcmp(src, "RIFF", 4) || memcmp(src + 8, "WAVE", 4)) {
        psp_ret(0x80630006u);
        return;
    }
    for (int i = 0; i < MAX_ATRAC_IDS; i++) {
        if (g_atrac[i].used) continue;
        popn_atrac *a = &g_atrac[i];
        memset(a, 0, sizeof *a);
        a->file_size = le32(src + 4) + 8;
        a->channels = 2;
        uint32_t rate = 44100, tag = 0;
        const uint8_t *extra = NULL;
        int extra_n = 0;
        uint32_t fact[3] = {0, 0, 0};
        int fact_n = 0;
        uint32_t smpl_ls = 0, smpl_le = 0;
        uint32_t p = 12;
        while (p + 8 <= size) {
            uint32_t csz = le32(src + p + 4);
            const uint8_t *c = src + p + 8;
            if (!memcmp(src + p, "fmt ", 4) && p + 8 + 18 <= size) {
                tag = le16(c);
                a->channels = (int)le16(c + 2);
                rate = le32(c + 4);
                a->align = le16(c + 12);
                if (csz >= 18 && le16(c + 16) && p + 8 + 18 + le16(c + 16) <= size) {
                    extra = c + 18;
                    extra_n = (int)le16(c + 16);
                }
            } else if (!memcmp(src + p, "fact", 4) && csz >= 4 && p + 8 + 4 <= size) {
                fact_n = (int)(csz / 4);
                if (fact_n > 3) fact_n = 3;
                for (int k = 0; k < fact_n && p + 8 + (uint32_t)(k + 1) * 4 <= size; k++)
                    fact[k] = le32(c + k * 4);
                a->total_samples = fact[0];
            } else if (!memcmp(src + p, "smpl", 4) && csz >= 36 && p + 8 + 36 <= size) {
                uint32_t nloops = le32(c + 28);
                if (nloops > 0 && csz >= 60 && p + 8 + 60 <= size) {
                    a->has_loop = 1;
                    smpl_ls = le32(c + 44);
                    smpl_le = le32(c + 48);
                }
            } else if (!memcmp(src + p, "data", 4)) {
                a->data_off = p + 8;
                a->data_size = csz;
                break;
            }
            p += 8 + csz + (csz & 1);
        }
        if (!a->data_off || !a->align) { psp_ret(0x80630006u); return; }
        if (a->data_off + a->data_size > a->file_size) a->data_size = a->file_size - a->data_off;
        a->total_frames = a->data_size / a->align;
        uint32_t raw_total = a->total_frames * AT3_FRAME_SAMPLES;
        if (raw_total == 0) { psp_ret(0x80630006u); return; }
        if (!a->total_samples) a->total_samples = raw_total;

        /* FFmpeg's ATRAC3+ decoder outputs with an extra 184-sample IPQF synthesis
         * delay relative to 3-word Sony 'fact' (which already includes +184 over
         * fact[1]) and +368 samples relative to 2-word 'fact' (pre-delay offset). */
        uint32_t shift = 0;
        if (tag != 0x270) {
            if (fact_n >= 3) {
                shift = 184;
                a->raw_start = fact[2] + shift;
            } else if (fact_n >= 2) {
                shift = 368;
                a->raw_start = fact[1] + shift;
            } else {
                a->raw_start = 0;
            }
        } else {
            a->raw_start = (fact_n >= 2) ? fact[1] : 0;
        }
        if (a->raw_start >= raw_total) a->raw_start = 0;
        a->raw_end = a->raw_start + a->total_samples - 1;
        if (a->raw_end >= raw_total) a->raw_end = raw_total - 1;

        if (a->has_loop) {
            a->loop_start = smpl_ls + shift;
            a->loop_end   = smpl_le + shift;
            if (a->loop_end >= raw_total) a->loop_end = raw_total - 1;
            if (a->loop_start > a->loop_end) a->has_loop = 0;
        }

        a->file = (uint8_t *)malloc(a->file_size);
        if (!a->file) { psp_ret(0x80630006u); return; }
        a->filled = size < a->file_size ? size : a->file_size;
        memcpy(a->file, src, a->filled);
        a->dec = at3_open(tag != 0x270, a->channels, (int)rate, (int)a->align, extra, extra_n);
        if (!a->dec) {
            psp_log("popn2: cannot open ATRAC decoder (tag 0x%X)\n", tag);
            atrac_free(a);
            psp_ret(0x80630006u);
            return;
        }
        a->used = 1;
        a->buf = buf;
        a->buf_size = size;
        a->cur_raw = a->raw_start;
        a->finished = 0;
        a->dec_frame = 0;
        a->cache_frame = -1;
        a->cache_len = 0;
        if (trace_enabled("POPN2_TRACE_ATRAC")) {
            psp_log("atrac: SetDataAndGetID id=%d frames=%u samples=%u raw=[%u..%u] has_loop=%d loop=[%u..%u] shift=%u\n",
                    i, a->total_frames, a->total_samples, a->raw_start, a->raw_end,
                    a->has_loop, a->loop_start, a->loop_end, shift);
        }
        psp_ret((uint32_t)i);
        return;
    }
    psp_ret(0x80630003u);
}

static void hle_AtracReleaseAtracID(void) {
    int id = (int)psp_arg(0);
    if (id >= 0 && id < MAX_ATRAC_IDS && g_atrac[id].used) atrac_free(&g_atrac[id]);
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static uint32_t atrac_frames_filled(const popn_atrac *a) {
    if (a->filled <= a->data_off) return 0;
    uint32_t have = (a->filled - a->data_off) / a->align;
    return have > a->total_frames ? a->total_frames : have;
}

static uint32_t atrac_ready_frames(const popn_atrac *a) {
    uint32_t have = atrac_frames_filled(a);
    uint32_t cur_f = a->cur_raw / AT3_FRAME_SAMPLES;
    return have > cur_f ? have - cur_f : 0;
}

/* Decode raw frame f into a->cache_pcm with 2-frame MDCT + IPQF priming on seek. */
static int atrac_ensure_frame(popn_atrac *a, uint32_t f) {
    if (f >= a->total_frames || f >= atrac_frames_filled(a)) return 0;
    if (a->cache_frame == (int)f) return a->cache_len > 0;
    if (a->dec_frame != (int)f) {
        at3_flush(a->dec);
        uint32_t prime = (f >= 2) ? (f - 2) : 0;
        for (uint32_t i = prime; i < f; i++) {
            const uint8_t *blk = a->file + a->data_off + (size_t)i * a->align;
            at3_decode(a->dec, blk, (int)a->align, a->cache_pcm, AT3_FRAME_SAMPLES);
        }
        a->dec_frame = (int)f;
    }
    const uint8_t *blk = a->file + a->data_off + (size_t)f * a->align;
    a->cache_len = at3_decode(a->dec, blk, (int)a->align, a->cache_pcm, AT3_FRAME_SAMPLES);
    a->cache_frame = (int)f;
    a->dec_frame = (int)f + 1;
    return a->cache_len > 0;
}

static void hle_AtracDecodeData(void) {
    popn_atrac *a = atrac_arg();
    uint32_t out_samples = psp_arg(1);
    uint32_t out_n       = psp_arg(2);
    uint32_t out_end     = psp_arg(3);
    uint32_t out_remain  = psp_arg(4);
    if (!a) { psp_ret(0x80630003u); return; }

    int n = 0, end = 0;
    int16_t *dst = (int16_t *)psp_mem_ptr(out_samples, AT3_FRAME_SAMPLES * 2u * (uint32_t)a->channels);
    if (a->finished) {
        end = 1;
    } else if (dst) {
        while (n < AT3_FRAME_SAMPLES) {
            int looping = (a->has_loop && a->loop_num != 0);
            uint32_t limit = looping ? a->loop_end : a->raw_end;
            if (a->cur_raw > limit) {
                if (looping) {
                    if (a->loop_num > 0) a->loop_num--;
                    if (trace_enabled("POPN2_TRACE_ATRAC"))
                        psp_log("atrac: DecodeData LOOP id=%u wrap %u -> %u\n", psp_arg(0), limit, a->loop_start);
                    a->cur_raw = a->loop_start;
                    continue;
                } else {
                    a->finished = 1;
                    end = 1;
                    break;
                }
            }
            uint32_t f = a->cur_raw / AT3_FRAME_SAMPLES;
            uint32_t off = a->cur_raw % AT3_FRAME_SAMPLES;
            if (!atrac_ensure_frame(a, f)) break;
            if (off >= (uint32_t)a->cache_len) {
                a->cur_raw = (f + 1) * AT3_FRAME_SAMPLES;
                continue;
            }
            uint32_t avail_in_frame = (uint32_t)a->cache_len - off;
            uint32_t avail_to_limit = limit - a->cur_raw + 1;
            uint32_t take = (uint32_t)(AT3_FRAME_SAMPLES - n);
            if (take > avail_in_frame) take = avail_in_frame;
            if (take > avail_to_limit) take = avail_to_limit;
            memcpy(dst + (size_t)n * (size_t)a->channels,
                   a->cache_pcm + (size_t)off * (size_t)a->channels,
                   (size_t)take * (size_t)a->channels * sizeof(int16_t));
            n += (int)take;
            a->cur_raw += take;
            if (a->cur_raw > limit) {
                if (looping) {
                    if (a->loop_num > 0) a->loop_num--;
                    if (trace_enabled("POPN2_TRACE_ATRAC"))
                        psp_log("atrac: DecodeData LOOP id=%u wrap %u -> %u (mid-block n=%d)\n",
                                psp_arg(0), limit, a->loop_start, n);
                    a->cur_raw = a->loop_start;
                } else {
                    a->finished = 1;
                    end = 1;
                    break;
                }
            }
        }
    }
    if (end && trace_enabled("POPN2_TRACE_ATRAC")) {
        psp_log("atrac: DecodeData END id=%u cur=%u/%u n=%d has_loop=%d loop_num=%d\n",
                psp_arg(0), a->cur_raw, a->raw_end, n, a->has_loop, a->loop_num);
    }
    if (dst && n < AT3_FRAME_SAMPLES)
        memset(dst + (size_t)n * a->channels, 0, (size_t)(AT3_FRAME_SAMPLES - n) * a->channels * 2);
    if (dst) psp_mem_note_write(out_samples, AT3_FRAME_SAMPLES * 2u * (uint32_t)a->channels);
    if (out_n)      psp_write32(out_n, (uint32_t)n);
    if (out_end)    psp_write32(out_end, (uint32_t)end);
    if (out_remain) psp_write32(out_remain, a->filled >= a->file_size ? (uint32_t)-1 : atrac_ready_frames(a));
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_AtracGetRemainFrame(void) {
    popn_atrac *a = atrac_arg();
    if (psp_arg(1)) psp_write32(psp_arg(1), !a || a->filled >= a->file_size ? (uint32_t)-1 : atrac_ready_frames(a));
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_AtracGetSecondBufferInfo(void) {
    if (psp_arg(1)) psp_write32(psp_arg(1), 0);
    if (psp_arg(2)) psp_write32(psp_arg(2), 0);
    psp_ret(0x80630022u);
}
static void hle_AtracGetStreamDataInfo(void) {
    popn_atrac *a = atrac_arg();
    uint32_t writable = 0, ofs = 0, buf = 0;
    if (a) {
        buf = a->buf;
        ofs = a->filled;
        writable = a->file_size - a->filled;
        if (writable > a->buf_size) writable = a->buf_size;
    }
    if (psp_arg(1)) psp_write32(psp_arg(1), buf);
    if (psp_arg(2)) psp_write32(psp_arg(2), writable);
    if (psp_arg(3)) psp_write32(psp_arg(3), ofs);
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_AtracAddStreamData(void) {
    popn_atrac *a = atrac_arg();
    uint32_t n = psp_arg(1);
    if (!a) { psp_ret(0x80630003u); return; }
    if (n > a->file_size - a->filled) n = a->file_size - a->filled;
    if (n > a->buf_size) n = a->buf_size;
    const uint8_t *src = n ? (const uint8_t *)psp_mem_ptr(a->buf, n) : NULL;
    if (src) { memcpy(a->file + a->filled, src, n); a->filled += n; }
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_AtracGetChannel(void) {
    popn_atrac *a = atrac_arg();
    if (psp_arg(1)) psp_write32(psp_arg(1), a ? (uint32_t)a->channels : 2);
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_AtracGetMaxSample(void) {
    if (psp_arg(1)) psp_write32(psp_arg(1), AT3_FRAME_SAMPLES);
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_AtracGetNextSample(void) {
    popn_atrac *a = atrac_arg();
    if (psp_arg(1)) psp_write32(psp_arg(1), a && !a->finished ? AT3_FRAME_SAMPLES : 0);
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_AtracGetSoundSample(void) {
    popn_atrac *a = atrac_arg();
    if (psp_arg(1)) psp_write32(psp_arg(1), a ? a->total_samples : 0);
    if (psp_arg(2)) {
        uint32_t ls = (a && a->has_loop)
            ? (a->loop_start >= a->raw_start ? a->loop_start - a->raw_start : 0)
            : (uint32_t)-1;
        psp_write32(psp_arg(2), ls);
    }
    if (psp_arg(3)) {
        uint32_t le = (a && a->has_loop)
            ? (a->loop_end >= a->raw_start ? a->loop_end - a->raw_start : 0)
            : (uint32_t)-1;
        psp_write32(psp_arg(3), le);
    }
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_AtracGetNextDecodePosition(void) {
    popn_atrac *a = atrac_arg();
    if (!a || a->finished) { psp_ret(0x80630024u); return; }
    uint32_t pos = a->cur_raw >= a->raw_start ? a->cur_raw - a->raw_start : 0;
    if (psp_arg(1)) psp_write32(psp_arg(1), pos);
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_AtracSetLoopNum(void) {
    popn_atrac *a = atrac_arg();
    int loop_num = (int)psp_arg(1);
    if (!a) { psp_ret(0x80630003u); return; }
    if (!a->has_loop) {
        /* Real PSP rejects sceAtracSetLoopNum on streams without a RIFF 'smpl' loop chunk. */
        a->loop_num = 0;
        if (trace_enabled("POPN2_TRACE_ATRAC"))
            psp_log("atrac: SetLoopNum id=%u req=%d -> 0x80630021 (no smpl loop)\n", psp_arg(0), loop_num);
        psp_ret(0x80630021u);
        return;
    }
    a->loop_num = loop_num;
    if (trace_enabled("POPN2_TRACE_ATRAC"))
        psp_log("atrac: SetLoopNum id=%u req=%d -> OK (loop=[%u..%u])\n",
                psp_arg(0), loop_num, a->loop_start, a->loop_end);
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_AtracGetBufferInfoForResetting(void) {
    uint32_t info = psp_arg(2);
    if (info) {
        void *p = psp_mem_ptr(info, 32);
        if (p) { memset(p, 0, 32); psp_mem_note_write(info, 32); }
    }
    psp_ret(SCE_KERNEL_ERROR_OK);
}
static void hle_AtracResetPlayPosition(void) {
    popn_atrac *a = atrac_arg();
    if (a) {
        uint32_t target = a->raw_start + psp_arg(1);
        if (target > a->raw_end) {
            a->cur_raw = a->raw_end + 1;
            a->finished = 1;
        } else {
            a->cur_raw = target;
            a->finished = 0;
        }
        uint32_t f = a->cur_raw / AT3_FRAME_SAMPLES;
        uint32_t need = a->data_off + (f + 1) * a->align;
        if (need > a->file_size) need = a->file_size;
        if (need > a->filled) a->filled = need;
        a->dec_frame = -1;
        a->cache_frame = -1;
    }
    psp_ret(SCE_KERNEL_ERROR_OK);
}

/* ---- sceLibFont / scePspNpDrm / sceWlan / sceNet (diagnostic stubs) ------ */

static void hle_FontGetCharInfo(void) {
    static int logged;
    if (logged++ < 5) psp_log("popn2: sceFontGetCharInfo(handle=0x%X, char=0x%X, info=0x%X)\n",
                              psp_arg(0), psp_arg(1), psp_arg(2));
    uint32_t info = psp_arg(2);
    if (info) {
        void *p = psp_mem_ptr(info, 60);
        if (p) { memset(p, 0, 60); psp_mem_note_write(info, 60); }
        /* Provide minimal advance so text layout doesn't divide by zero */
        psp_write32(info + 0, 8);  /* bitmapWidth */
        psp_write32(info + 4, 12); /* bitmapHeight */
        psp_write32(info + 20, 8 << 6); /* advanceH (26.6 fixed) */
    }
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_FontGetCharGlyphImage_Clip(void) {
    static int logged;
    if (logged++ < 5) psp_log("popn2: sceFontGetCharGlyphImage_Clip(handle=0x%X, char=0x%X)\n",
                              psp_arg(0), psp_arg(1));
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_WlanGetEtherAddr(void) {
    uint32_t out = psp_arg(0);
    if (out) {
        const uint8_t mac[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
        for (int i = 0; i < 6; i++) psp_write8(out + (uint32_t)i, mac[i]);
    }
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_LoadExec(void) {
    psp_log("popn2: sceKernelLoadExec called (not launching another module)\n");
    psp_ret(SCE_KERNEL_ERROR_OK);
}

void popn2_hle_register(void) {
    /* SysMemUserForUser */
    psp_hle_register(0x1B4217BC, "SysMemUserForUser", "sceKernelSetCompiledSdkVersion603_605", hle_ok);

    /* Kernel_Library */
    psp_hle_register(0xA089ECA4, "Kernel_Library", "sceKernelMemset",         hle_KernelMemset);
    psp_hle_register(0x1839852A, "Kernel_Library", "sceKernelMemcpy",         hle_KernelMemcpy);
    psp_hle_register(0xBEA46419, "Kernel_Library", "sceKernelLockLwMutex",    hle_LockLwMutex);
    psp_hle_register(0x15B6446B, "Kernel_Library", "sceKernelUnlockLwMutex",  hle_UnlockLwMutex);
    psp_hle_register(0xFA835CDE, "Kernel_Library", "sceKernelTryLockLwMutex", hle_TryLockLwMutex);

    /* ThreadManForUser (LwMutex + FPL) */
    psp_hle_register(0x19CFF145, "ThreadManForUser", "sceKernelCreateLwMutex", hle_CreateLwMutex);
    psp_hle_register(0x60107536, "ThreadManForUser", "sceKernelDeleteLwMutex", hle_DeleteLwMutex);
    psp_hle_register(0xC07BB470, "ThreadManForUser", "sceKernelCreateFpl",     hle_CreateFpl);
    psp_hle_register(0xED1410E0, "ThreadManForUser", "sceKernelDeleteFpl",     hle_DeleteFpl);
    psp_hle_register(0xD979E9BF, "ThreadManForUser", "sceKernelAllocateFpl",   hle_AllocateFpl);
    psp_hle_register(0xF6414A71, "ThreadManForUser", "sceKernelFreeFpl",       hle_FreeFpl);

    /* UtilsForUser / IoFileMgrForUser / LoadExecForUser */
    psp_hle_register(0x3EE30821, "UtilsForUser",     "sceKernelDcacheWritebackRange", hle_ok);
    psp_hle_register(0xE95A012B, "IoFileMgrForUser", "sceIoIoctlAsync",               hle_ok);
    psp_hle_register(0xBD2F1094, "LoadExecForUser",  "sceKernelLoadExec",             hle_LoadExec);

    /* sceUmdUser */
    psp_hle_register(0xC6183D47, "sceUmdUser", "sceUmdActivate",               hle_UmdActivate);
    psp_hle_register(0xE83742BA, "sceUmdUser", "sceUmdDeactivate",             hle_ok);
    psp_hle_register(0x46EBB729, "sceUmdUser", "sceUmdCheckMedium",            hle_UmdCheckMedium);
    psp_hle_register(0x8EF08FCE, "sceUmdUser", "sceUmdWaitDriveStat",          hle_ok);
    psp_hle_register(0x4A9E5E29, "sceUmdUser", "sceUmdWaitDriveStatCB",        hle_ok);
    psp_hle_register(0x6B4A146C, "sceUmdUser", "sceUmdGetDriveStat",           hle_UmdGetDriveStat);
    psp_hle_register(0x56202973, "sceUmdUser", "sceUmdWaitDriveStatWithTimer", hle_ok);
    psp_hle_register(0x6AF9B50A, "sceUmdUser", "sceUmdCancelWaitDriveStat",    hle_ok);
    psp_hle_register(0xAEE7404D, "sceUmdUser", "sceUmdRegisterUMDCallBack",    hle_UmdRegisterUMDCallBack);

    /* sceDisplay */
    psp_hle_register(0x984C27E7, "sceDisplay", "sceDisplayWaitVblankStart", hle_DisplayWaitVblankStart);
    psp_hle_register(0x9C6EAAD7, "sceDisplay", "sceDisplayGetVcount",       hle_DisplayGetVcount);
    psp_hle_register(0xDBA6C4C4, "sceDisplay", "sceDisplayGetFramePerSec",  hle_DisplayGetFramePerSec);

    /* sceRtc */
    psp_hle_register(0x4CFA57B0, "sceRtc", "sceRtcGetCurrentClock",          hle_RtcGetCurrentClock);
    psp_hle_register(0xE7C27D1B, "sceRtc", "sceRtcGetCurrentClockLocalTime", hle_RtcGetCurrentClockLocalTime);
    psp_hle_register(0x6FF40ACC, "sceRtc", "sceRtcGetTick",                  hle_RtcGetTick);

    /* sceUtility */
    psp_hle_register(0xA5DA2406, "sceUtility", "sceUtilityGetSystemParamInt",            hle_UtilityGetSystemParamInt);
    psp_hle_register(0x2A2B3DE0, "sceUtility", "sceUtilityLoadModule",                   hle_ok);
    psp_hle_register(0xE49BFE92, "sceUtility", "sceUtilityUnloadModule",                 hle_ok);
    psp_hle_register(0x50C4CD57, "sceUtility", "sceUtilitySavedataInitStart",            hle_SavedataInitStart);
    psp_hle_register(0xD4B95FFB, "sceUtility", "sceUtilitySavedataUpdate",               hle_SavedataUpdate);
    psp_hle_register(0x9790B33C, "sceUtility", "sceUtilitySavedataShutdownStart",        hle_SavedataShutdownStart);
    psp_hle_register(0x8874DBE0, "sceUtility", "sceUtilitySavedataGetStatus",            hle_SavedataGetStatus);
    psp_hle_register(0x2AD8E239, "sceUtility", "sceUtilityMsgDialogInitStart",           hle_MsgDialogInitStart);
    psp_hle_register(0x95FC253B, "sceUtility", "sceUtilityMsgDialogUpdate",              hle_MsgDialogUpdate);
    psp_hle_register(0x67AF3428, "sceUtility", "sceUtilityMsgDialogShutdownStart",       hle_MsgDialogShutdownStart);
    psp_hle_register(0x9A1C91D7, "sceUtility", "sceUtilityMsgDialogGetStatus",           hle_MsgDialogGetStatus);
    psp_hle_register(0x4928BD96, "sceUtility", "sceUtilityMsgDialogAbort",               hle_MsgDialogAbort);
    psp_hle_register(0x24AC31EB, "sceUtility", "sceUtilityGamedataInstallInitStart",     hle_InstallInitStart);
    psp_hle_register(0x4AECD179, "sceUtility", "sceUtilityGamedataInstallUpdate",        hle_InstallUpdate);
    psp_hle_register(0x32E32DCB, "sceUtility", "sceUtilityGamedataInstallShutdownStart", hle_InstallShutdownStart);
    psp_hle_register(0xB57E95D9, "sceUtility", "sceUtilityGamedataInstallGetStatus",     hle_InstallGetStatus);
    psp_hle_register(0x180F7B62, "sceUtility", "sceUtilityGamedataInstallAbort",         hle_ok);
    psp_hle_register(0xF6269B82, "sceUtility", "sceUtilityOskInitStart",                 hle_OskInitStart);
    psp_hle_register(0x4B85C861, "sceUtility", "sceUtilityOskUpdate",                    hle_OskUpdate);
    psp_hle_register(0x3DFAEBA9, "sceUtility", "sceUtilityOskShutdownStart",             hle_OskShutdownStart);
    psp_hle_register(0xF3F76017, "sceUtility", "sceUtilityOskGetStatus",                 hle_OskGetStatus);
    psp_hle_register(0x4DB1E739, "sceUtility", "sceUtilityNetconfInitStart",             hle_NetconfInitStart);
    psp_hle_register(0x91E70E35, "sceUtility", "sceUtilityNetconfUpdate",                hle_NetconfUpdate);
    psp_hle_register(0xF88155F6, "sceUtility", "sceUtilityNetconfShutdownStart",         hle_NetconfShutdownStart);
    psp_hle_register(0x6332AA39, "sceUtility", "sceUtilityNetconfGetStatus",             hle_NetconfGetStatus);

    /* sceAtrac3plus */
    psp_hle_register(0x7A20E7AF, "sceAtrac3plus", "sceAtracSetDataAndGetID",           hle_AtracSetDataAndGetID);
    psp_hle_register(0x61EB33F5, "sceAtrac3plus", "sceAtracReleaseAtracID",            hle_AtracReleaseAtracID);
    psp_hle_register(0x6A8C3CD5, "sceAtrac3plus", "sceAtracDecodeData",                hle_AtracDecodeData);
    psp_hle_register(0x9AE849A7, "sceAtrac3plus", "sceAtracGetRemainFrame",            hle_AtracGetRemainFrame);
    psp_hle_register(0x5D268707, "sceAtrac3plus", "sceAtracGetStreamDataInfo",         hle_AtracGetStreamDataInfo);
    psp_hle_register(0x7DB31251, "sceAtrac3plus", "sceAtracAddStreamData",             hle_AtracAddStreamData);
    psp_hle_register(0x83E85EA0, "sceAtrac3plus", "sceAtracGetSecondBufferInfo",       hle_AtracGetSecondBufferInfo);
    psp_hle_register(0x83BF7AFD, "sceAtrac3plus", "sceAtracSetSecondBuffer",           hle_ok);
    psp_hle_register(0xE23E3A35, "sceAtrac3plus", "sceAtracGetNextDecodePosition",     hle_AtracGetNextDecodePosition);
    psp_hle_register(0xA2BBA8BE, "sceAtrac3plus", "sceAtracGetSoundSample",            hle_AtracGetSoundSample);
    psp_hle_register(0x31668BAA, "sceAtrac3plus", "sceAtracGetChannel",                hle_AtracGetChannel);
    psp_hle_register(0xD6A5F2F7, "sceAtrac3plus", "sceAtracGetMaxSample",              hle_AtracGetMaxSample);
    psp_hle_register(0x36FAABFB, "sceAtrac3plus", "sceAtracGetNextSample",             hle_AtracGetNextSample);
    psp_hle_register(0x868120B5, "sceAtrac3plus", "sceAtracSetLoopNum",                hle_AtracSetLoopNum);
    psp_hle_register(0xCA3CA3D2, "sceAtrac3plus", "sceAtracGetBufferInfoForReseting",  hle_AtracGetBufferInfoForResetting);
    psp_hle_register(0x2DD3E298, "sceAtrac3plus", "sceAtracGetBufferInfoForResetting", hle_AtracGetBufferInfoForResetting);
    psp_hle_register(0x644E5607, "sceAtrac3plus", "sceAtracResetPlayPosition",         hle_AtracResetPlayPosition);
    psp_hle_register(0xE88F759B, "sceAtrac3plus", "sceAtracGetInternalErrorInfo",      hle_ok);

    /* sceLibFont */
    psp_hle_register(0xDCC80C2F, "sceLibFont", "sceFontGetCharInfo",            hle_FontGetCharInfo);
    psp_hle_register(0xCA1E6945, "sceLibFont", "sceFontGetCharGlyphImage_Clip", hle_FontGetCharGlyphImage_Clip);

    /* scePspNpDrm_user (DLC/DRM stubs for base MVP) */
    psp_hle_register(0xA1336091, "scePspNpDrm_user", "sceNpDrmSetLicenseeKey", hle_ok);
    psp_hle_register(0x08D98894, "scePspNpDrm_user", "sceNpDrmEdataSetupKey",  hle_ok);

    /* sceWlanDrv + sceNet* (offline Ad-Hoc stubs for single-player MVP) */
    psp_hle_register(0x0C622081, "sceWlanDrv", "sceWlanGetEtherAddr", hle_WlanGetEtherAddr);
    static const uint32_t net_stubs[] = {
        0x281928A9u, 0x39AF39A6u, 0x89360950u, /* sceNet */
        0x6F92741Bu, 0x7F27BB5Eu, 0xA62C6F57u, 0xABED3790u, 0xDFE53E03u, 0xE1D621D7u, /* sceNetAdhoc */
        0x2A2A1E07u, 0x32B156B3u, 0x5E3D4B79u, 0x7945ECDAu, 0x8F58BEDFu,
        0x93EF3843u, 0xB58E61B7u, 0xCA5EDA6Fu, 0xF16EAF4Fu, 0xF79472D7u, /* sceNetAdhocMatching */
        0x08FFF7A0u, 0x20B317A0u, 0x34401D65u, 0x6402490Bu, 0x75ECD386u,
        0x9D689E13u, 0xE162CB14u, 0xE26F226Eu, /* sceNetAdhocctl */
    };
    for (size_t i = 0; i < sizeof(net_stubs) / sizeof(net_stubs[0]); i++) {
        psp_hle_register_unnamed(net_stubs[i], "sceNet", hle_ret_neg);
    }
}
