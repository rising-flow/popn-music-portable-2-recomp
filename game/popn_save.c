/* popn_save -- Save Data manager (5 profile slots, Party Mode MapInit.arc
 * auto-population, and 100% Full Unlock) for Pop'n Music Portable 2 (ULJM05959). */

#include "popn_save.h"

#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#  include <direct.h>
#else
#  include <sys/stat.h>
#endif

/* ---- Compact self-contained zlib inflate (from psprecomp/tex_png.c) -------- */
typedef struct { const uint8_t *p; size_t n, i; uint32_t bits; int nbits; } z_br;
typedef struct { short count[16], symbol[288]; } z_huff;

static int z_bits(z_br *b, int n) {
    while (b->nbits < n) {
        if (b->i >= b->n) return -1;
        b->bits |= (uint32_t)b->p[b->i++] << b->nbits;
        b->nbits += 8;
    }
    int v = (int)(b->bits & ((1u << n) - 1u));
    b->bits >>= n;
    b->nbits -= n;
    return v;
}

static int z_huff_build(z_huff *h, const uint8_t *lengths, int n) {
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[lengths[i]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len <= 15; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return -1;
    }
    short offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (int i = 0; i < n; i++)
        if (lengths[i]) h->symbol[offs[lengths[i]]++] = (short)i;
    return 0;
}

static int z_huff_decode(z_br *b, const z_huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        int bit = z_bits(b, 1);
        if (bit < 0) return -1;
        code |= bit;
        int c = h->count[len];
        if (code - first < c) return h->symbol[index + (code - first)];
        index += c;
        first = (first + c) << 1;
        code <<= 1;
    }
    return -1;
}

static const short k_lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                   35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const short k_lext[29]  = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                   3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const short k_dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                   257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
                                   8193, 12289, 16385, 24577 };
static const short k_dext[30]  = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                   7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static int z_inflate_codes(z_br *b, uint8_t *out, size_t out_n, size_t *pos,
                           const z_huff *lit, const z_huff *dst) {
    for (;;) {
        int sym = z_huff_decode(b, lit);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (*pos >= out_n) return -1;
            out[(*pos)++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            sym -= 257;
            if (sym >= 29) return -1;
            int extra = z_bits(b, k_lext[sym]);
            if (extra < 0) return -1;
            size_t len = (size_t)(k_lbase[sym] + extra);
            int ds = z_huff_decode(b, dst);
            if (ds < 0 || ds >= 30) return -1;
            extra = z_bits(b, k_dext[ds]);
            if (extra < 0) return -1;
            size_t dist = (size_t)(k_dbase[ds] + extra);
            if (dist > *pos) return -1;
            for (size_t k = 0; k < len; k++) {
                if (*pos >= out_n) return -1;
                out[*pos] = out[*pos - dist];
                (*pos)++;
            }
        }
    }
}

static int z_inflate_dynamic(z_br *b, uint8_t *out, size_t out_n, size_t *pos) {
    static const uint8_t k_ord[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                                       11, 4, 12, 3, 13, 2, 14, 1, 15 };
    int hlit = z_bits(b, 5), hdist = z_bits(b, 5), hclen = z_bits(b, 4);
    if (hlit < 0 || hdist < 0 || hclen < 0) return -1;
    hlit += 257; hdist += 1; hclen += 4;
    if (hlit > 286 || hdist > 30) return -1;
    uint8_t lens[320];
    memset(lens, 0, sizeof lens);
    for (int i = 0; i < hclen; i++) {
        int v = z_bits(b, 3);
        if (v < 0) return -1;
        lens[k_ord[i]] = (uint8_t)v;
    }
    z_huff cl;
    if (z_huff_build(&cl, lens, 19) != 0) return -1;
    uint8_t lengths[320];
    int n = 0;
    while (n < hlit + hdist) {
        int sym = z_huff_decode(b, &cl);
        if (sym < 0) return -1;
        if (sym < 16) {
            lengths[n++] = (uint8_t)sym;
        } else {
            int rep, val = 0;
            if (sym == 16) {
                if (n == 0) return -1;
                val = lengths[n - 1];
                rep = z_bits(b, 2);
                if (rep < 0) return -1;
                rep += 3;
            } else if (sym == 17) {
                rep = z_bits(b, 3);
                if (rep < 0) return -1;
                rep += 3;
            } else {
                rep = z_bits(b, 7);
                if (rep < 0) return -1;
                rep += 11;
            }
            if (n + rep > hlit + hdist) return -1;
            while (rep--) lengths[n++] = (uint8_t)val;
        }
    }
    if (lengths[256] == 0) return -1;
    z_huff lit, dst;
    if (z_huff_build(&lit, lengths, hlit) != 0) return -1;
    if (z_huff_build(&dst, lengths + hlit, hdist) != 0) return -1;
    return z_inflate_codes(b, out, out_n, pos, &lit, &dst);
}

static int z_inflate_fixed(z_br *b, uint8_t *out, size_t out_n, size_t *pos) {
    uint8_t lengths[288];
    for (int i = 0; i < 144; i++) lengths[i] = 8;
    for (int i = 144; i < 256; i++) lengths[i] = 9;
    for (int i = 256; i < 280; i++) lengths[i] = 7;
    for (int i = 280; i < 288; i++) lengths[i] = 8;
    z_huff lit, dst;
    if (z_huff_build(&lit, lengths, 288) != 0) return -1;
    for (int i = 0; i < 30; i++) lengths[i] = 5;
    if (z_huff_build(&dst, lengths, 30) != 0) return -1;
    return z_inflate_codes(b, out, out_n, pos, &lit, &dst);
}

static int z_inflate_zlib(const uint8_t *in, size_t in_n, uint8_t *out, size_t out_n) {
    if (in_n < 6) return -1;
    if ((in[0] & 0x0F) != 8) return -1;
    if (((in[0] << 8) | in[1]) % 31 != 0) return -1;
    if (in[1] & 0x20) return -1;
    z_br b = { in + 2, in_n - 2, 0, 0, 0 };
    size_t pos = 0;
    int final;
    do {
        final = z_bits(&b, 1);
        int type = z_bits(&b, 2);
        if (final < 0 || type < 0) return -1;
        if (type == 0) {
            b.bits = 0; b.nbits = 0;
            if (b.i + 4 > b.n) return -1;
            unsigned len = (unsigned)b.p[b.i] | ((unsigned)b.p[b.i + 1] << 8);
            unsigned nlen = (unsigned)b.p[b.i + 2] | ((unsigned)b.p[b.i + 3] << 8);
            b.i += 4;
            if ((len ^ 0xFFFFu) != nlen) return -1;
            if (b.i + len > b.n || pos + len > out_n) return -1;
            memcpy(out + pos, b.p + b.i, len);
            b.i += len;
            pos += len;
        } else if (type == 1) {
            if (z_inflate_fixed(&b, out, out_n, &pos) != 0) return -1;
        } else if (type == 2) {
            if (z_inflate_dynamic(&b, out, out_n, &pos) != 0) return -1;
        } else {
            return -1;
        }
    } while (!final);
    return pos == out_n ? 0 : -1;
}

static uint32_t rd32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd16_le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static void wr32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu); p[3] = (uint8_t)((v >> 24) & 0xFFu);
}
static void wr16_le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

/* ---- State ----------------------------------------------------------------- */
static char g_data_root[1024] = "work/data";
static int  g_active_slot = 1; /* 1..5 */

static void save_mkdirs(const char *path) {
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char c = *p; *p = '\0';
#ifdef _WIN32
            _mkdir(tmp);
#else
            mkdir(tmp, 0755);
#endif
            *p = c;
        }
    }
#ifdef _WIN32
    _mkdir(tmp);
#else
    mkdir(tmp, 0755);
#endif
}

static void make_save_dir(char *out, size_t cap) {
    snprintf(out, cap, "%s/ms/PSP/SAVEDATA/ULJM05959", g_data_root);
}

static void make_active_path(char *out, size_t cap) {
    snprintf(out, cap, "%s/ms/PSP/SAVEDATA/ULJM05959/POP2DAT", g_data_root);
}

static void make_slot_path(int slot_1based, char *out, size_t cap) {
    snprintf(out, cap, "%s/ms/PSP/SAVEDATA/ULJM05959/POP2DAT_slot%d", g_data_root, slot_1based);
}

static int read_entire_file(const char *path, uint8_t **out_buf, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz <= 0) { fclose(f); return -1; }
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return -1; }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (n != (size_t)sz) { free(buf); return -1; }
    *out_buf = buf;
    *out_len = (size_t)sz;
    return 0;
}

static int write_entire_file(const char *path, const uint8_t *buf, size_t len) {
    char dir[1200];
    snprintf(dir, sizeof dir, "%s", path);
    char *s1 = strrchr(dir, '/');
    char *s2 = strrchr(dir, '\\');
    char *slash = (s1 > s2) ? s1 : s2;
    if (slash) { *slash = '\0'; save_mkdirs(dir); }
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(buf, 1, len, f);
    fclose(f);
    return (n == len) ? 0 : -1;
}

static int has_valid_party_maps(const uint8_t *buf, size_t len) {
    if (!buf || len < POPN_SAVE_SIZE) return 0;
    const uint8_t *m0 = buf + POPN_SAVE_MAPS_OFF;
    return (m0[0] == 'M' && m0[1] == 'P' && m0[2] == 0 && m0[3] == 0);
}

int popn_save_ensure_party_maps(uint8_t *buf, size_t len, const char *data_root) {
    if (!buf || len != POPN_SAVE_SIZE) return -1;
    if (has_valid_party_maps(buf, len)) return 0;

    const char *root = (data_root && *data_root) ? data_root : g_data_root;
    char pak_path[1200];
    snprintf(pak_path, sizeof pak_path, "%s/disc/PSP_GAME/USRDIR/MSICON.pak", root);

    uint8_t *pak_raw = NULL;
    size_t pak_raw_len = 0;
    if (read_entire_file(pak_path, &pak_raw, &pak_raw_len) != 0) return -1;
    if (pak_raw_len < 16 || pak_raw[0] != 'Z' || pak_raw[1] != 'C') {
        free(pak_raw);
        return -1;
    }

    uint32_t pak_usz = rd32_le(pak_raw + 4);
    if (pak_usz < 32 || pak_usz > 4u * 1024u * 1024u) { free(pak_raw); return -1; }
    uint8_t *pak = (uint8_t *)malloc(pak_usz);
    if (!pak) { free(pak_raw); return -1; }
    int ok = 0;
    if (pak_raw[2] == 0) {
        if (pak_raw_len >= 8 + pak_usz) { memcpy(pak, pak_raw + 8, pak_usz); ok = 1; }
    } else if (pak_raw[2] == 1) {
        ok = (z_inflate_zlib(pak_raw + 8, pak_raw_len - 8, pak, pak_usz) == 0);
    }
    free(pak_raw);
    if (!ok || pak[0] != 'A' || pak[1] != 'C') { free(pak); return -1; }

    uint16_t cnt = rd16_le(pak + 2);
    int injected = 0;
    for (uint16_t i = 0; i < cnt; i++) {
        size_t eoff = 8u + (size_t)i * 12u;
        if (eoff + 12u > pak_usz) break;
        uint32_t hash = rd32_le(pak + eoff);
        uint32_t off  = rd32_le(pak + eoff + 4);
        uint32_t sz   = rd32_le(pak + eoff + 8);
        if (hash != 0x4A690AA0u) continue; /* MSICON/MapInit.arc */
        if ((size_t)off + (size_t)sz > pak_usz || sz < 16) break;

        const uint8_t *arc_blk = pak + off;
        uint8_t *arc_alloc = NULL;
        const uint8_t *arc = NULL;
        size_t arc_len = 0;
        if (arc_blk[0] == 'Z' && arc_blk[1] == 'C') {
            uint32_t aus = rd32_le(arc_blk + 4);
            if (arc_blk[2] == 0 && (size_t)sz >= 8u + aus) {
                arc = arc_blk + 8; arc_len = aus;
            } else if (arc_blk[2] == 1 && aus <= 1024u * 1024u) {
                arc_alloc = (uint8_t *)malloc(aus);
                if (arc_alloc && z_inflate_zlib(arc_blk + 8, sz - 8, arc_alloc, aus) == 0) {
                    arc = arc_alloc; arc_len = aus;
                }
            }
        }
        if (arc && arc_len >= 16 && arc[0] == 'A' && arc[1] == 'C') {
            uint16_t scnt = rd16_le(arc + 2);
            if (scnt > 6) scnt = 6;
            for (uint16_t j = 0; j < scnt; j++) {
                size_t se = 8u + (size_t)j * 12u;
                if (se + 12u > arc_len) break;
                uint32_t soff = rd32_le(arc + se + 4);
                uint32_t ssz  = rd32_le(arc + se + 8);
                if ((size_t)soff + (size_t)ssz > arc_len || ssz < 12) continue;
                const uint8_t *mb = arc + soff;
                if (mb[0] != 'Z' || mb[1] != 'C') continue;
                uint32_t mus = rd32_le(mb + 4);
                if (mus > POPN_SAVE_MAP_STRIDE) continue;
                uint8_t *dst = buf + POPN_SAVE_MAPS_OFF + (size_t)j * POPN_SAVE_MAP_STRIDE;
                memset(dst, 0, POPN_SAVE_MAP_STRIDE);
                if (mb[2] == 0 && (size_t)ssz >= 8u + mus) {
                    memcpy(dst, mb + 8, mus);
                    injected++;
                } else if (mb[2] == 1) {
                    if (z_inflate_zlib(mb + 8, ssz - 8, dst, mus) == 0) injected++;
                }
            }
        }
        free(arc_alloc);
        break;
    }
    free(pak);
    return (injected == 6) ? 1 : -1;
}

static void hot_reload_guest_ram(const uint8_t *buf) {
    if (!buf) return;
    void *ram = psp_mem_ptr(POPN_SAVE_RAM_ADDR, POPN_SAVE_SIZE);
    if (ram) {
        memcpy(ram, buf, POPN_SAVE_SIZE);
        psp_mem_note_write(POPN_SAVE_RAM_ADDR, POPN_SAVE_SIZE);
    }
}

static void decode_player_name(const uint8_t *buf, char *out, size_t cap) {
    if (!buf || !out || cap == 0) return;
    size_t j = 0;
    for (int i = 0; i < 8 && j + 1 < cap; i++) {
        uint16_t ch = rd16_le(buf + 8 + i * 2);
        if (ch == 0) break;
        if (ch >= 0x20 && ch <= 0x7E) {
            out[j++] = (char)ch;
        } else if (ch >= 0xFF01 && ch <= 0xFF5E) {
            out[j++] = (char)(ch - 0xFEE0);
        } else {
            /* Non-ASCII (e.g. katakana "ポップン") -> represent cleanly in 5x7 ASCII font */
            out[j++] = '?';
        }
    }
    out[j] = '\0';
    if (j == 0 || (j == 4 && strcmp(out, "????") == 0)) {
        snprintf(out, cap, "POPN");
    }
}

static int check_is_full_unlock(const uint8_t *buf, size_t len) {
    if (!buf || len < POPN_SAVE_SIZE) return 0;
    for (size_t i = 0; i < POPN_SAVE_UNLOCK_LEN; i++) {
        if (buf[POPN_SAVE_UNLOCK_OFF + i] != 0xFFu) return 0;
    }
    return 1;
}

static void apply_full_unlock_buf(uint8_t *buf) {
    memset(buf + POPN_SAVE_UNLOCK_OFF, 0xFF, POPN_SAVE_UNLOCK_LEN);
}

static void build_fresh_save_buf(uint8_t *buf, int slot_1based, int full_unlock) {
    memset(buf, 0, POPN_SAVE_SIZE);
    /* Header: version 3, size 0x53F38 */
    wr32_le(buf + 0x00000, 3u);
    wr32_le(buf + 0x00004, POPN_SAVE_SIZE);
    /* Player name UTF-16LE: "POPN1".."POPN5" */
    char nm[16];
    snprintf(nm, sizeof nm, "POPN%d", slot_1based);
    for (int i = 0; nm[i] && i < 7; i++) {
        wr16_le(buf + 0x00008 + i * 2, (uint16_t)(uint8_t)nm[i]);
    }
    /* Default Party settings (from 0x0008FD4C) */
    wr16_le(buf + 0x00048, 0x005Eu);
    wr16_le(buf + 0x0004A, 0x005Eu);
    wr16_le(buf + 0x0004C, 0x005Eu);
    wr16_le(buf + 0x0004E, 0x0065u);
    wr32_le(buf + 0x00050, 1u);
    wr16_le(buf + 0x00054, 0x00C7u);
    /* Song play-status array (0x00608..0x00685) = 0xFF (unplayed) */
    memset(buf + 0x00608, 0xFF, 126);
    /* Default in-game key config (from 0x0008F514) */
    wr32_le(buf + 0x00688, 0x00000001u);
    wr32_le(buf + 0x00690, 0x00000001u);
    buf[0x006A8] = 0x7Fu; buf[0x006A9] = 0x40u; buf[0x006AA] = 0x7Fu;
    wr32_le(buf + 0x006B4, 0x00C000C0u);
    wr32_le(buf + 0x006B8, 0x00100110u);
    wr32_le(buf + 0x006BC, 0x00208020u);
    wr32_le(buf + 0x006C0, 0x00001200u);
    wr32_le(buf + 0x006C4, 0x00006000u);
    wr32_le(buf + 0x006D4, 0x00000100u);
    wr32_le(buf + 0x006D8, 0x00C000C0u);
    wr32_le(buf + 0x006DC, 0x00100010u);
    wr32_le(buf + 0x006E0, 0x00208020u);
    wr32_le(buf + 0x006E4, 0x00001000u);
    wr32_le(buf + 0x006E8, 0x00006000u);
    wr32_le(buf + 0x006EC, 0x00000200u);
    wr32_le(buf + 0x006F4, 0x00800080u);
    wr32_le(buf + 0x006F8, 0x00000100u);
    wr32_le(buf + 0x006FC, 0x00400040u);
    wr32_le(buf + 0x00700, 0x00100010u);
    wr32_le(buf + 0x00704, 0x00208020u);
    wr32_le(buf + 0x00708, 0x00001000u);
    wr32_le(buf + 0x0070C, 0x00004000u);
    wr32_le(buf + 0x00710, 0x00000200u);
    wr32_le(buf + 0x00714, 0x00002000u);
    /* Default Party avatar ID "K010101" */
    memcpy(buf + 0x18788, "K010101", 7);
    buf[0x1879C] = 0x00u; buf[0x1879D] = 0xFFu; buf[0x1879E] = 0xFFu;
    /* Default Party room flags */
    wr32_le(buf + 0x53AD8, 1u);
    wr32_le(buf + 0x53B30, 1u);
    wr32_le(buf + 0x53B3C, 1u);
    buf[0x53D00] = 1u;
    buf[0x53E04] = 1u;
    /* Default starting unlocks (when not full_unlock) */
    if (full_unlock) {
        apply_full_unlock_buf(buf);
    } else {
        static const uint8_t k_def_e33[16] = {
            0x18,0xFE,0xFF,0x03,0x80,0x03,0x06,0x10,0x00,0xC0,0x03,0x01,0x00,0x00,0x00,0x00
        };
        static const uint8_t k_def_e92[10] = {
            0xF8,0x3F,0x0D,0xE8,0x87,0xA0,0x39,0x84,0x7F,0x00
        };
        static const uint8_t k_def_f00[10] = {
            0xFC,0xFF,0x07,0x00,0x07,0x0C,0x20,0x00,0x80,0x07
        };
        memcpy(buf + 0x53E33, k_def_e33, sizeof k_def_e33);
        memcpy(buf + 0x53E92, k_def_e92, sizeof k_def_e92);
        buf[0x53EA8] = 0x08u; buf[0x53EA9] = 0x80u;
        buf[0x53EAC] = 0x80u; buf[0x53EAE] = 0x08u;
        buf[0x53EB2] = 0x80u; buf[0x53EC0] = 0x20u;
        buf[0x53EE9] = 0x80u;
        memcpy(buf + 0x53F00, k_def_f00, sizeof k_def_f00);
    }
    /* Footer flag (0x0008F4C0) */
    buf[0x53F31] = 0x01u;
    /* Extract all 6 authentic Party Mode maps from MSICON.pak -> MapInit.arc */
    popn_save_ensure_party_maps(buf, POPN_SAVE_SIZE, g_data_root);
}

void popn_save_init(const char *data_root, int active_slot_1based) {
    if (data_root && *data_root) {
        snprintf(g_data_root, sizeof g_data_root, "%s", data_root);
    }
    if (active_slot_1based < 1 || active_slot_1based > POPN_SAVE_SLOTS) active_slot_1based = 1;
    g_active_slot = active_slot_1based;

    char act_path[1200], slot_path[1200];
    make_active_path(act_path, sizeof act_path);
    make_slot_path(g_active_slot, slot_path, sizeof slot_path);

    uint8_t *buf = NULL;
    size_t len = 0;
    if (read_entire_file(act_path, &buf, &len) == 0 && len == POPN_SAVE_SIZE) {
        int fixed = popn_save_ensure_party_maps(buf, len, g_data_root);
        if (fixed == 1) write_entire_file(act_path, buf, len);
        /* Seed active slot file if it doesn't exist yet */
        FILE *sf = fopen(slot_path, "rb");
        if (sf) {
            fclose(sf);
        } else {
            write_entire_file(slot_path, buf, len);
        }
        free(buf);
    } else {
        free(buf);
        /* If POP2DAT is missing but the active slot file exists, restore it */
        buf = NULL; len = 0;
        if (read_entire_file(slot_path, &buf, &len) == 0 && len == POPN_SAVE_SIZE) {
            popn_save_ensure_party_maps(buf, len, g_data_root);
            write_entire_file(act_path, buf, len);
            free(buf);
        } else {
            free(buf);
        }
    }
}

int popn_save_get_active_slot(void) {
    return g_active_slot;
}

void popn_save_on_game_write(uint8_t *buf, size_t len) {
    if (!buf || len != POPN_SAVE_SIZE) return;
    popn_save_ensure_party_maps(buf, len, g_data_root);
    char slot_path[1200];
    make_slot_path(g_active_slot, slot_path, sizeof slot_path);
    write_entire_file(slot_path, buf, len);
}

int popn_save_get_slot_info(int slot_1based, popn_save_slot_info *out) {
    if (!out || slot_1based < 1 || slot_1based > POPN_SAVE_SLOTS) return -1;
    memset(out, 0, sizeof *out);
    out->is_active = (slot_1based == g_active_slot) ? 1 : 0;

    char path[1200];
    make_slot_path(slot_1based, path, sizeof path);
    uint8_t *buf = NULL;
    size_t len = 0;
    if (read_entire_file(path, &buf, &len) != 0) return 0;
    if (len == POPN_SAVE_SIZE) {
        out->exists = 1;
        out->has_party_maps = has_valid_party_maps(buf, len);
        out->is_full_unlock = check_is_full_unlock(buf, len);
        decode_player_name(buf, out->player_name, sizeof out->player_name);
    }
    free(buf);
    return 0;
}

int popn_save_select_slot(int slot_1based) {
    if (slot_1based < 1 || slot_1based > POPN_SAVE_SLOTS) return -1;
    char slot_path[1200], act_path[1200];
    make_slot_path(slot_1based, slot_path, sizeof slot_path);
    make_active_path(act_path, sizeof act_path);

    uint8_t *buf = NULL;
    size_t len = 0;
    if (read_entire_file(slot_path, &buf, &len) != 0 || len != POPN_SAVE_SIZE) {
        free(buf);
        return -1;
    }
    if (popn_save_ensure_party_maps(buf, len, g_data_root) == 1) {
        write_entire_file(slot_path, buf, len);
    }
    if (write_entire_file(act_path, buf, len) != 0) {
        free(buf);
        return -1;
    }
    g_active_slot = slot_1based;
    hot_reload_guest_ram(buf);
    free(buf);
    return 0;
}

int popn_save_create_slot(int slot_1based, int full_unlock) {
    if (slot_1based < 1 || slot_1based > POPN_SAVE_SLOTS) return -1;
    uint8_t *buf = (uint8_t *)malloc(POPN_SAVE_SIZE);
    if (!buf) return -1;
    build_fresh_save_buf(buf, slot_1based, full_unlock);

    char slot_path[1200], act_path[1200];
    make_slot_path(slot_1based, slot_path, sizeof slot_path);
    make_active_path(act_path, sizeof act_path);
    int r1 = write_entire_file(slot_path, buf, POPN_SAVE_SIZE);
    int r2 = write_entire_file(act_path, buf, POPN_SAVE_SIZE);
    if (r1 == 0 && r2 == 0) {
        g_active_slot = slot_1based;
        hot_reload_guest_ram(buf);
    }
    free(buf);
    return (r1 == 0 && r2 == 0) ? 0 : -1;
}

int popn_save_apply_full_unlock(int slot_1based) {
    if (slot_1based < 1 || slot_1based > POPN_SAVE_SLOTS) return -1;
    char slot_path[1200], act_path[1200];
    make_slot_path(slot_1based, slot_path, sizeof slot_path);
    make_active_path(act_path, sizeof act_path);

    uint8_t *buf = NULL;
    size_t len = 0;
    if (read_entire_file(slot_path, &buf, &len) != 0 || len != POPN_SAVE_SIZE) {
        free(buf);
        return -1;
    }
    popn_save_ensure_party_maps(buf, len, g_data_root);
    apply_full_unlock_buf(buf);
    int r = write_entire_file(slot_path, buf, len);
    if (r == 0 && slot_1based == g_active_slot) {
        write_entire_file(act_path, buf, len);
        hot_reload_guest_ram(buf);
    }
    free(buf);
    return r;
}

int popn_save_delete_slot(int slot_1based) {
    if (slot_1based < 1 || slot_1based > POPN_SAVE_SLOTS) return -1;
    char slot_path[1200], act_path[1200];
    make_slot_path(slot_1based, slot_path, sizeof slot_path);
    make_active_path(act_path, sizeof act_path);
    remove(slot_path);
    if (slot_1based == g_active_slot) {
        remove(act_path);
    }
    return 0;
}

/* ---- Self-tests (isolated temp dir) --------------------------------------- */
int popn_save_run_self_tests(void) {
    int fail = 0;
    char saved_root[1024];
    int saved_slot = g_active_slot;
    snprintf(saved_root, sizeof saved_root, "%s", g_data_root);

    /* Use a temp test root for ms/ writes, while still testing MSICON.pak if present */
    snprintf(g_data_root, sizeof g_data_root, "work/_test_save_tmp");
    g_active_slot = 1;
    for (int s = 1; s <= POPN_SAVE_SLOTS; s++) popn_save_delete_slot(s);

    /* 1. Empty slot info */
    popn_save_slot_info info;
    if (popn_save_get_slot_info(2, &info) != 0 || info.exists != 0) fail++;

    /* 2. Create normal slot 2 */
    if (popn_save_create_slot(2, 0) != 0) fail++;
    if (popn_save_get_active_slot() != 2) fail++;
    if (popn_save_get_slot_info(2, &info) != 0 || !info.exists || info.is_full_unlock ||
        strcmp(info.player_name, "POPN2") != 0) fail++;

    /* 3. Create full unlock slot 4 */
    if (popn_save_create_slot(4, 1) != 0) fail++;
    if (popn_save_get_active_slot() != 4) fail++;
    if (popn_save_get_slot_info(4, &info) != 0 || !info.exists || !info.is_full_unlock ||
        strcmp(info.player_name, "POPN4") != 0) fail++;

    /* 4. Apply full unlock to existing slot 2 */
    if (popn_save_apply_full_unlock(2) != 0) fail++;
    if (popn_save_get_slot_info(2, &info) != 0 || !info.is_full_unlock) fail++;

    /* 5. Select slot 2 */
    if (popn_save_select_slot(2) != 0 || popn_save_get_active_slot() != 2) fail++;

    /* 6. Delete slot 4 */
    if (popn_save_delete_slot(4) != 0) fail++;
    if (popn_save_get_slot_info(4, &info) != 0 || info.exists != 0) fail++;

    /* 7. Test MSICON.pak extraction directly against work/data if present */
    uint8_t *tmp = (uint8_t *)calloc(1, POPN_SAVE_SIZE);
    if (tmp) {
        int r = popn_save_ensure_party_maps(tmp, POPN_SAVE_SIZE, "work/data");
        /* Only assert if MSICON.pak exists in CWD */
        FILE *chk = fopen("work/data/disc/PSP_GAME/USRDIR/MSICON.pak", "rb");
        if (chk) {
            fclose(chk);
            if (r != 1 || !has_valid_party_maps(tmp, POPN_SAVE_SIZE)) fail++;
            /* Calling again must be idempotent (returns 0) */
            if (popn_save_ensure_party_maps(tmp, POPN_SAVE_SIZE, "work/data") != 0) fail++;
        }
        free(tmp);
    }

    /* Clean up temp slot files */
    for (int s = 1; s <= POPN_SAVE_SLOTS; s++) popn_save_delete_slot(s);
    snprintf(g_data_root, sizeof g_data_root, "%s", saved_root);
    g_active_slot = saved_slot;
    return fail;
}
