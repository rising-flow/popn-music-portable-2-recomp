/* popn_overlay -- In-Game Overlay Menu (Esc) for Pop'n Music Portable 2 Recomp. */

#include "popn_overlay.h"
#include "popn_save.h"

#include <psprecomp/audio_hist.h>
#include <psprecomp/window.h>

#include <SDL.h>

#include <ctype.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Color helpers (RGBA8 in memory: 0xAABBGGRR) --------------------------- */
static inline uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

static inline void blend_px(uint32_t *dst, uint32_t src) {
    uint32_t sa = (src >> 24) & 0xFFu;
    if (sa == 0) return;
    if (sa == 255) { *dst = src; return; }
    uint32_t d = *dst;
    uint32_t ia = 255u - sa;
    uint32_t r = (((src & 0xFFu) * sa) + ((d & 0xFFu) * ia)) / 255u;
    uint32_t g = ((((src >> 8) & 0xFFu) * sa) + (((d >> 8) & 0xFFu) * ia)) / 255u;
    uint32_t b = ((((src >> 16) & 0xFFu) * sa) + (((d >> 16) & 0xFFu) * ia)) / 255u;
    uint32_t a = sa + ((((d >> 24) & 0xFFu) * ia) / 255u);
    if (a > 255u) a = 255u;
    *dst = (a << 24) | (b << 16) | (g << 8) | r;
}

/* ---- Compact 5x7 ASCII bitmap font (rows stored in 7 bytes, bits 4..0) ----- */
static const uint8_t k_font5x7[96][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /*   */
    {0x04,0x04,0x04,0x04,0x00,0x04,0x00}, /* ! */
    {0x0A,0x0A,0x00,0x00,0x00,0x00,0x00}, /* " */
    {0x0A,0x1F,0x0A,0x0A,0x1F,0x0A,0x00}, /* # */
    {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04}, /* $ */
    {0x18,0x19,0x02,0x04,0x08,0x13,0x03}, /* % */
    {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}, /* & */
    {0x04,0x04,0x00,0x00,0x00,0x00,0x00}, /* ' */
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, /* ( */
    {0x08,0x04,0x02,0x02,0x02,0x04,0x08}, /* ) */
    {0x00,0x04,0x15,0x0E,0x15,0x04,0x00}, /* * */
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}, /* + */
    {0x00,0x00,0x00,0x00,0x04,0x04,0x08}, /* , */
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, /* - */
    {0x00,0x00,0x00,0x00,0x00,0x04,0x00}, /* . */
    {0x01,0x01,0x02,0x04,0x08,0x10,0x10}, /* / */
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, /* 2 */
    {0x0E,0x11,0x01,0x06,0x01,0x11,0x0E}, /* 3 */
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* 5 */
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* 6 */
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* 9 */
    {0x00,0x04,0x00,0x00,0x04,0x00,0x00}, /* : */
    {0x00,0x04,0x00,0x00,0x04,0x04,0x08}, /* ; */
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02}, /* < */
    {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}, /* = */
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08}, /* > */
    {0x0E,0x11,0x01,0x02,0x04,0x00,0x04}, /* ? */
    {0x0E,0x11,0x17,0x15,0x17,0x10,0x0E}, /* @ */
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* A */
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* B */
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* C */
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, /* D */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* E */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* F */
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, /* G */
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* H */
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* I */
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, /* J */
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* K */
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* L */
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, /* M */
    {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, /* N */
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* O */
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* P */
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* Q */
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* R */
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* S */
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* T */
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* U */
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* V */
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, /* W */
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, /* X */
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, /* Y */
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* Z */
    {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}, /* [ */
    {0x10,0x10,0x08,0x04,0x02,0x01,0x01}, /* \ */
    {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}, /* ] */
    {0x04,0x0A,0x11,0x00,0x00,0x00,0x00}, /* ^ */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}, /* _ */
    {0x08,0x04,0x00,0x00,0x00,0x00,0x00}, /* ` */
    {0x00,0x00,0x0E,0x01,0x0F,0x11,0x0F}, /* a */
    {0x10,0x10,0x1E,0x11,0x11,0x11,0x1E}, /* b */
    {0x00,0x00,0x0E,0x10,0x10,0x11,0x0E}, /* c */
    {0x01,0x01,0x0F,0x11,0x11,0x11,0x0F}, /* d */
    {0x00,0x00,0x0E,0x11,0x1F,0x10,0x0E}, /* e */
    {0x06,0x08,0x08,0x1E,0x08,0x08,0x08}, /* f */
    {0x00,0x00,0x0F,0x11,0x0F,0x01,0x0E}, /* g */
    {0x10,0x10,0x1E,0x11,0x11,0x11,0x11}, /* h */
    {0x04,0x00,0x0C,0x04,0x04,0x04,0x0E}, /* i */
    {0x02,0x00,0x06,0x02,0x02,0x12,0x0C}, /* j */
    {0x10,0x10,0x12,0x14,0x18,0x14,0x12}, /* k */
    {0x0C,0x04,0x04,0x04,0x04,0x04,0x0E}, /* l */
    {0x00,0x00,0x1A,0x15,0x15,0x11,0x11}, /* m */
    {0x00,0x00,0x1E,0x11,0x11,0x11,0x11}, /* n */
    {0x00,0x00,0x0E,0x11,0x11,0x11,0x0E}, /* o */
    {0x00,0x00,0x1E,0x11,0x1E,0x10,0x10}, /* p */
    {0x00,0x00,0x0F,0x11,0x0F,0x01,0x01}, /* q */
    {0x00,0x00,0x16,0x19,0x10,0x10,0x10}, /* r */
    {0x00,0x00,0x0F,0x10,0x0E,0x01,0x1E}, /* s */
    {0x08,0x08,0x1E,0x08,0x08,0x09,0x06}, /* t */
    {0x00,0x00,0x11,0x11,0x11,0x13,0x0D}, /* u */
    {0x00,0x00,0x11,0x11,0x11,0x0A,0x04}, /* v */
    {0x00,0x00,0x11,0x11,0x15,0x15,0x0A}, /* w */
    {0x00,0x00,0x11,0x0A,0x04,0x0A,0x11}, /* x */
    {0x00,0x00,0x11,0x11,0x0F,0x01,0x0E}, /* y */
    {0x00,0x00,0x1F,0x02,0x04,0x08,0x1F}, /* z */
    {0x02,0x04,0x04,0x08,0x04,0x04,0x02}, /* { */
    {0x04,0x04,0x04,0x04,0x04,0x04,0x04}, /* | */
    {0x08,0x04,0x04,0x02,0x04,0x04,0x08}, /* } */
    {0x00,0x08,0x15,0x02,0x00,0x00,0x00}, /* ~ */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00},
};

/* ---- Drawing primitives in logical 480x272 coordinates (scaled to w x h) --- */
typedef struct {
    uint32_t *px;
    int       w;
    int       h;
    int       sx; /* integer scale factor w/480 (usually 1..4) */
} ov_canvas;

static void fill_rect(const ov_canvas *c, int x, int y, int rw, int rh, uint32_t col) {
    int x0 = (x * c->w) / 480;
    int y0 = (y * c->h) / 272;
    int x1 = ((x + rw) * c->w) / 480;
    int y1 = ((y + rh) * c->h) / 272;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    for (int py = y0; py < y1; py++) {
        uint32_t *row = c->px + py * c->w;
        for (int px = x0; px < x1; px++) blend_px(&row[px], col);
    }
}

static void draw_border(const ov_canvas *c, int x, int y, int rw, int rh, uint32_t col) {
    fill_rect(c, x, y, rw, 1, col);
    fill_rect(c, x, y + rh - 1, rw, 1, col);
    fill_rect(c, x, y, 1, rh, col);
    fill_rect(c, x + rw - 1, y, 1, rh, col);
}

static void draw_char(const ov_canvas *c, int x, int y, char ch, uint32_t col) {
    unsigned char uc = (unsigned char)ch;
    if (uc < 32 || uc > 126) uc = '?';
    const uint8_t *glyph = k_font5x7[uc - 32];
    for (int r = 0; r < 7; r++) {
        uint8_t bits = glyph[r];
        if (!bits) continue;
        for (int col_i = 0; col_i < 5; col_i++) {
            if (bits & (1u << (4 - col_i))) {
                fill_rect(c, x + col_i, y + r, 1, 1, col);
            }
        }
    }
}

static void draw_text(const ov_canvas *c, int x, int y, const char *s, uint32_t col) {
    int cx = x;
    for (; *s; s++) {
        if (*s == '\n') { cx = x; y += 9; continue; }
        draw_char(c, cx, y, *s, col);
        cx += 6;
    }
}

static void draw_text_right(const ov_canvas *c, int rx, int y, const char *s, uint32_t col) {
    int len = (int)strlen(s);
    draw_text(c, rx - len * 6, y, s, col);
}

/* Word-wrapped text inside a box of max_chars_per_line. */
static void draw_text_wrapped(const ov_canvas *c, int x, int y, int max_cols, int max_lines,
                              const char *s, uint32_t col) {
    int line = 0;
    while (*s && line < max_lines) {
        while (*s == ' ') s++;
        if (!*s) break;
        int n = 0;
        int last_space = -1;
        while (s[n] && s[n] != '\n' && n < max_cols) {
            if (s[n] == ' ') last_space = n;
            n++;
        }
        int cut = n;
        if (s[n] && s[n] != '\n' && last_space > 0) cut = last_space;
        for (int i = 0; i < cut; i++) draw_char(c, x + i * 6, y + line * 9, s[i], col);
        s += cut;
        if (*s == '\n' || *s == ' ') s++;
        line++;
    }
}

/* ---- Menu definitions ------------------------------------------------------ */

typedef enum {
    PAGE_MAIN = 0,
    PAGE_CONTROLS = 1,
    PAGE_KEY_KBD = 2,
    PAGE_KEY_HID = 3,
    PAGE_SYNC = 4,
    PAGE_AUDIO = 5,
    PAGE_VIDEO = 6,
    PAGE_SAVES = 7,
    PAGE_SAVE_SLOT = 8,
    PAGE_EXTRAS = 9
} ov_page;

typedef enum {
    ACT_NONE = 0,
    /* Main */
    ACT_RESUME,
    ACT_GOTO_CONTROLS,
    ACT_GOTO_SYNC,
    ACT_GOTO_AUDIO,
    ACT_GOTO_VIDEO,
    ACT_GOTO_SAVES,
    ACT_GOTO_EXTRAS,
    ACT_RESTART,
    ACT_QUIT,
    /* Controls */
    ACT_GOTO_KEY_KBD,
    ACT_GOTO_KEY_HID,
    ACT_ARCADE_MODE,
    ACT_TOGGLE_ARCADE_KBD,
    ACT_TOGGLE_ARCADE_HID,
    ACT_RESET_CONTROLS,
    /* Key slots (0..10 encoded as ACT_KBD_SLOT_0 + i / ACT_HID_SLOT_0 + i) */
    ACT_KBD_SLOT_BASE = 100,
    ACT_HID_SLOT_BASE = 120,
    /* Sync */
    ACT_AUDIO_OFFSET = 200,
    ACT_VISUAL_OFFSET,
    ACT_KEY_TRIM,
    ACT_RESET_SYNC,
    /* Audio */
    ACT_MASTER_VOL = 220,
    ACT_AUDIO_BUF,
    /* Video */
    ACT_DISP_MODE = 240,
    ACT_VSYNC,
    ACT_SCALE_PLACEHOLDER,
    /* Extras */
    ACT_LANG_PLACEHOLDER = 260,
    ACT_P1_PLACEHOLDER,
    /* Save Data Manager */
    ACT_SAVE_SLOT_BASE = 270, /* +0..+4 for Slots 1..5 */
    ACT_SAVE_SELECT = 280,
    ACT_SAVE_CREATE_NORMAL,
    ACT_SAVE_CREATE_FULL,
    ACT_SAVE_APPLY_FULL,
    ACT_SAVE_DELETE,
    /* Common */
    ACT_BACK = 300
} ov_action;

typedef struct {
    const char *label;
    ov_action   action;
    int         adjustable; /* 1 if Left/Right or < > clicks change its value */
    const char *help;       /* What it does + practical example */
} ov_item;

static const ov_item k_page_main[] = {
    { "Continuar",              ACT_RESUME,        0, "Fecha o menu overlay e retorna imediatamente ao jogo. Exemplo: aperte ESC ou clique aqui apos ajustar o offset." },
    { "Controles (Key Config)", ACT_GOTO_CONTROLS, 0, "Configura teclado (9 botoes), controle arcade HID e modo Arcade/Menu. Exemplo: remapeie CFVGBHNJM ou descubra os botoes b0..b8 do seu ASC." },
    { "Sincronia / Offset",     ACT_GOTO_SYNC,     0, "Ajusta Audio Offset e Visual Offset separadamente em milissegundos. Exemplo: corrija se sente que precisa apertar antes da batida para tirar COOL." },
    { "Audio",                  ACT_GOTO_AUDIO,    0, "Controla o volume master e o tamanho do buffer de audio WASAPI. Exemplo: diminua o volume ou teste 10 ms para menor latencia." },
    { "Video",                  ACT_GOTO_VIDEO,    0, "Altera modo de tela (Janela/Sem Borda/Tela Cheia) e VSync. Exemplo: desligue VSync para cortar 1-2 frames de atraso visual." },
    { "Gerenciar Saves (5)",    ACT_GOTO_SAVES,    0, "Gerencia 5 slots de perfis de save: criar, trocar, deletar ou ativar Full Unlock (100%). Exemplo: crie um perfil 100% no Slot 2 sem perder o Slot 1." },
    { "Extras (Em Breve)",      ACT_GOTO_EXTRAS,   0, "Espaco reservado para Traducao PT-BR/EN e Pack Pop'n Portable 1 (BYOD). Exemplo: ative ou desative expansoes sem alterar a ISO." },
    { "Reiniciar Jogo (Reset)", ACT_RESTART,       0, "Reinicia o jogo de forma limpa para a tela inicial, recarregando o save ativo. Exemplo: use para voltar ao titulo ou aplicar mudancas de buffer/VSync." },
    { "Sair do Jogo",           ACT_QUIT,          0, "Encerra Pop'n Music Portable 2 de forma limpa e salva as configuracoes. Exemplo: use esta opcao para fechar sem perder ajustes." },
};

static const ov_item k_page_controls[] = {
    { "Teclado Arcade (9 Botoes)",    ACT_GOTO_KEY_KBD,      0, "Remapeia as 9 teclas das cores Pop'n + Start/Select no teclado. Exemplo: clique em um botao e aperte a tecla desejada para trocar." },
    { "Controle HID Arcade (USB)",    ACT_GOTO_KEY_HID,      0, "Remapeia botoes fisicos (b0..b10, hat, eixos) do seu controle arcade HID. Exemplo: clique em Vermelho e aperte o botao central do ASC." },
    { "Modo Arcade (F6)",             ACT_ARCADE_MODE,       1, "Alterna deteccao automatica entre Gameplay (9B) e Menus. Exemplo: deixe em AUTO; use FORCAR GAMEPLAY se quiser testar os 9 botoes fora da musica." },
    { "Teclado Arcade Ativo",         ACT_TOGGLE_ARCADE_KBD, 1, "Ativa ou desativa a camada de 9 botoes no teclado (CFVGBHNJM). Exemplo: desligue se for jogar apenas com controle tradicional." },
    { "Controle HID Arcade Ativo",    ACT_TOGGLE_ARCADE_HID, 1, "Ativa ou desativa leitura de controles arcade HID USB. Exemplo: mantenha Ligado ao usar DAO/Gamo2/YuanCon/Sanwa." },
    { "Restaurar Controles Padrao",   ACT_RESET_CONTROLS,    0, "Volta teclado para CFVGBHNJM, HID para b0..b10 e menus para o padrao Pop'n. Exemplo: use se alguma tecla ficou trocada por engano." },
    { "Voltar",                       ACT_BACK,              0, "Retorna ao Menu Principal (atalho: ESC ou clique direito)." },
};

static const ov_item k_page_sync[] = {
    { "Audio Offset (ms)",   ACT_AUDIO_OFFSET,  1, "Desloca o som da musica (BGM) frente ao judgement. Exemplo: se precisa apertar ANTES da batida para tirar COOL, aumente para +15 ms ou +25 ms." },
    { "Visual Offset (ms)",  ACT_VISUAL_OFFSET, 1, "Desloca apenas a posicao visual das notas na linha sem mexer no som. Exemplo: se precisa apertar ANTES da nota chegar na linha, aumente para +15 ms." },
    { "Keysound Trim (ms)",  ACT_KEY_TRIM,      1, "Adiciona atraso fino nos keysounds (ch2) frente ao BGM (ch1). Exemplo: deixe em 0 ms para resposta imediata ou +5 ms se soar adiantado." },
    { "Zerar Offsets (0ms)", ACT_RESET_SYNC,    0, "Reseta Audio Offset, Visual Offset e Keysound Trim para 0 ms. Exemplo: use para voltar a referencia padrao antes de recalibrar." },
    { "Voltar",              ACT_BACK,          0, "Retorna ao Menu Principal (alteracoes ja sao salvas automaticamente em controls.cfg)." },
};

static const ov_item k_page_audio[] = {
    { "Volume Master",       ACT_MASTER_VOL, 1, "Ajusta o volume geral do jogo em tempo real (0% a 100%). Exemplo: use Esquerda/Direita ou clique em < > para ajustar sem sair da musica." },
    { "Buffer WASAPI (ms)",  ACT_AUDIO_BUF,  1, "Tamanho do buffer de saida de audio (aplica ao reiniciar). Exemplo: 10 ms da menor latencia; use 16 ms ou 32 ms se ouvir estalos." },
    { "Voltar",              ACT_BACK,       0, "Retorna ao Menu Principal (alteracoes salvas em controls.cfg)." },
};

static const ov_item k_page_video[] = {
    { "Modo de Tela",        ACT_DISP_MODE,         1, "Alterna entre Janela, Tela Cheia Sem Borda e Tela Cheia Exclusiva. Exemplo: Sem Borda permite Alt+Tab instantaneo com tela inteira." },
    { "VSync",               ACT_VSYNC,             1, "Sincronia vertical (aplica ao reiniciar). Exemplo: Desligado reduz em 1-2 frames o atraso visual; Ligado evita rasgos na imagem." },
    { "Escala Interna",      ACT_SCALE_PLACEHOLDER, 0, "Aumento de resolucao interna Vulkan (2x/3x/4x) - planejado no backlog. Exemplo: permanecera em 1x (PSP) ate ativarmos o modulo HD." },
    { "Voltar",              ACT_BACK,              0, "Retorna ao Menu Principal (alteracoes salvas em controls.cfg)." },
};

static const ov_item k_page_extras[] = {
    { "Idioma / Traducao",   ACT_LANG_PLACEHOLDER, 0, "Overlay de traducao PT-BR / EN sem modificar a ISO - planejado no backlog. Exemplo: permitira alternar entre Japones e Portugues." },
    { "Pack Portable 1",     ACT_P1_PLACEHOLDER,   0, "Expansao BYOD com musicas do Pop'n Music Portable 1 - planejado no backlog. Exemplo: adiciona faixas sem afetar o save do Portable 2." },
    { "Voltar",              ACT_BACK,             0, "Retorna ao Menu Principal." },
};

static const char *const k_slot_labels[POPN_SLOT_COUNT] = {
    "1: Branco E",  "2: Amarelo E", "3: Verde E", "4: Azul E", "5: Vermelho",
    "6: Azul D",    "7: Verde D",   "8: Amarelo D","9: Branco D",
    "Start",        "Select"
};

static const uint32_t k_popn_colors[9] = {
    0xFFF0F0F0u, /* 1 White  */
    0xFF30D8F8u, /* 2 Yellow (ABGR) */
    0xFF50D050u, /* 3 Green  */
    0xFFF09030u, /* 4 Blue   */
    0xFF4040F8u, /* 5 Red    */
    0xFFF09030u, /* 6 Blue   */
    0xFF50D050u, /* 7 Green  */
    0xFF30D8F8u, /* 8 Yellow */
    0xFFF0F0F0u  /* 9 White  */
};

/* ---- State ----------------------------------------------------------------- */
static atomic_int      g_open = 0;
static atomic_int      g_restart_req = 0;
static atomic_uint_fast64_t g_gen = 2; /* 1 is reserved for closed state so Vulkan caches it */
static atomic_int      g_visual_offset_ms = 0;
static atomic_int      g_cfg_dirty = 0;

static ov_page         g_page = PAGE_MAIN;
static int             g_sel = 0;
static int             g_scroll = 0;
static int             g_capture_slot = -1; /* >=0 when waiting for key/HID press */
static int             g_capture_hid = 0;   /* 0=kbd, 1=hid */
static int             g_save_sel_slot = 1; /* 1..5 currently inspected slot in PAGE_SAVE_SLOT */
static int             g_save_del_confirm = 0;
static popn_save_slot_info g_save_info[POPN_SAVE_SLOTS];
static uint32_t        g_live_9btn_mask = 0;/* live 9-button state for visual indicator */

static popn_input_config g_ov_cfg;
static char            g_cfg_path[1024] = "controls.cfg";
static char            g_status_msg[96] = "";
static uint32_t        g_status_ticks = 0;

/* Input edge-detection state inside overlay */
static uint32_t        g_prev_nav_bits = 0;
static uint32_t        g_repeat_ticks = 0;
static uint8_t         g_prev_ks[512];
static uint64_t        g_prev_hid_btns = 0;
static uint8_t         g_prev_hid_hat = 0;

static void bump_gen(void) { atomic_fetch_add(&g_gen, 1); }

static void set_status(const char *msg) {
    snprintf(g_status_msg, sizeof g_status_msg, "%s", msg ? msg : "");
    g_status_ticks = SDL_GetTicks();
    bump_gen();
}

static void apply_cfg_live(void) {
    popn_input_update_config(&g_ov_cfg);
    psp_audio_set_master_volume(g_ov_cfg.master_volume);
    psp_audio_set_bgm_offset_ms(g_ov_cfg.audio_offset_ms);
    psp_audio_set_key_trim_ms(g_ov_cfg.key_trim_ms);
    atomic_store(&g_visual_offset_ms, g_ov_cfg.visual_offset_ms);
    atomic_store(&g_cfg_dirty, 1);
    bump_gen();
}

static void flush_cfg_to_disk(void) {
    if (atomic_exchange(&g_cfg_dirty, 0)) {
        popn_input_save_config(&g_ov_cfg, g_cfg_path);
    }
}

static void refresh_save_slots(void) {
    for (int i = 0; i < POPN_SAVE_SLOTS; i++) {
        popn_save_get_slot_info(i + 1, &g_save_info[i]);
    }
}

static int page_item_count(ov_page p) {
    switch (p) {
    case PAGE_MAIN:      return (int)(sizeof(k_page_main) / sizeof(k_page_main[0]));
    case PAGE_CONTROLS:  return (int)(sizeof(k_page_controls) / sizeof(k_page_controls[0]));
    case PAGE_KEY_KBD:   return POPN_SLOT_COUNT + 1; /* 11 slots + Voltar */
    case PAGE_KEY_HID:   return POPN_SLOT_COUNT + 1;
    case PAGE_SYNC:      return (int)(sizeof(k_page_sync) / sizeof(k_page_sync[0]));
    case PAGE_AUDIO:     return (int)(sizeof(k_page_audio) / sizeof(k_page_audio[0]));
    case PAGE_VIDEO:     return (int)(sizeof(k_page_video) / sizeof(k_page_video[0]));
    case PAGE_SAVES:     return POPN_SAVE_SLOTS + 1; /* 5 slots + Voltar */
    case PAGE_SAVE_SLOT: {
        int exists = (g_save_sel_slot >= 1 && g_save_sel_slot <= POPN_SAVE_SLOTS)
                   ? g_save_info[g_save_sel_slot - 1].exists : 0;
        return exists ? 4 : 3;
    }
    case PAGE_EXTRAS:    return (int)(sizeof(k_page_extras) / sizeof(k_page_extras[0]));
    }
    return 0;
}

static const char *const k_save_slot_labels[POPN_SAVE_SLOTS] = {
    "Slot 1", "Slot 2", "Slot 3", "Slot 4", "Slot 5"
};

static ov_item get_page_item(ov_page p, int idx) {
    ov_item empty = { "", ACT_NONE, 0, "" };
    if (idx < 0 || idx >= page_item_count(p)) return empty;
    switch (p) {
    case PAGE_MAIN:     return k_page_main[idx];
    case PAGE_CONTROLS: return k_page_controls[idx];
    case PAGE_SYNC:     return k_page_sync[idx];
    case PAGE_AUDIO:    return k_page_audio[idx];
    case PAGE_VIDEO:    return k_page_video[idx];
    case PAGE_EXTRAS:   return k_page_extras[idx];
    case PAGE_SAVES:
        if (idx < POPN_SAVE_SLOTS) {
            ov_item it = { k_save_slot_labels[idx], (ov_action)(ACT_SAVE_SLOT_BASE + idx), 0,
                "Seleciona este perfil de save para criar, carregar, aplicar Full Unlock (100%) ou deletar. Exemplo: mantenha um save normal no Slot 1 e um 100% no Slot 2." };
            return it;
        } else {
            ov_item it = { "Voltar", ACT_BACK, 0, "Retorna ao Menu Principal." };
            return it;
        }
    case PAGE_SAVE_SLOT: {
        int exists = (g_save_sel_slot >= 1 && g_save_sel_slot <= POPN_SAVE_SLOTS)
                   ? g_save_info[g_save_sel_slot - 1].exists : 0;
        if (!exists) {
            if (idx == 0) {
                ov_item it = { "Criar Novo Save (Normal)", ACT_SAVE_CREATE_NORMAL, 0,
                    "Cria um perfil zerado com todos os 6 mapas do Party Mode prontos e ativa este slot. Exemplo: ideal para comecar a campanha do zero." };
                return it;
            } else if (idx == 1) {
                ov_item it = { "Criar Save Full Unlock (100%)", ACT_SAVE_CREATE_FULL, 0,
                    "Cria um perfil novo com TODAS as musicas, personagens, itens e mapas liberados (100%). Exemplo: perfeito para jogar qualquer musica no Free Play na hora." };
                return it;
            } else {
                ov_item it = { "Voltar", ACT_BACK, 0, "Retorna a lista dos 5 slots de save." };
                return it;
            }
        } else {
            if (idx == 0) {
                ov_item it = { "Usar / Carregar este Slot", ACT_SAVE_SELECT, 0,
                    "Define este perfil como o save ativo e recarrega na memoria do jogo. Exemplo: troque de perfil e volte ao menu do jogo para atualizar as musicas." };
                return it;
            } else if (idx == 1) {
                ov_item it = { "Aplicar Full Unlock (100%)", ACT_SAVE_APPLY_FULL, 0,
                    "Desbloqueia 100% das musicas, personagens e itens NESTE save mantendo seus recordes. Exemplo: use para liberar tudo sem perder seus scores." };
                return it;
            } else if (idx == 2) {
                ov_item it = { g_save_del_confirm ? "CONFIRMAR: DELETAR SAVE?" : "Deletar este Save", ACT_SAVE_DELETE, 0,
                    "Remove permanentemente este slot de save (exige 2 confirmacoes para seguranca). Exemplo: apague um perfil de teste para liberar o slot." };
                return it;
            } else {
                ov_item it = { "Voltar", ACT_BACK, 0, "Retorna a lista dos 5 slots de save." };
                return it;
            }
        }
    }
    case PAGE_KEY_KBD:
        if (idx < POPN_SLOT_COUNT) {
            ov_item it = { k_slot_labels[idx], (ov_action)(ACT_KBD_SLOT_BASE + idx), 0,
                "Define a tecla deste botao no teclado. Exemplo: clique ou aperte Enter aqui e pressione a nova tecla (ESC cancela)." };
            return it;
        } else {
            ov_item it = { "Voltar", ACT_BACK, 0, "Retorna ao menu de Controles (as teclas ja estao salvas em controls.cfg)." };
            return it;
        }
    case PAGE_KEY_HID:
        if (idx < POPN_SLOT_COUNT) {
            ov_item it = { k_slot_labels[idx], (ov_action)(ACT_HID_SLOT_BASE + idx), 0,
                "Define o botao fisico do controle arcade HID (b0..b63, hat, eixo). Exemplo: clique ou aperte Enter e pressione o botao no seu controle." };
            return it;
        } else {
            ov_item it = { "Voltar", ACT_BACK, 0, "Retorna ao menu de Controles (os botoes HID ja estao salvos em controls.cfg)." };
            return it;
        }
    }
    return empty;
}

static const char *page_title(ov_page p) {
    static char slot_hdr[48];
    switch (p) {
    case PAGE_MAIN:      return "POP'N RECOMP - MENU PRINCIPAL";
    case PAGE_CONTROLS:  return "CONTROLES (KEY CONFIG)";
    case PAGE_KEY_KBD:   return "KEY CONFIG - TECLADO ARCADE";
    case PAGE_KEY_HID:   return "KEY CONFIG - CONTROLE HID ARCADE";
    case PAGE_SYNC:      return "SINCRONIA / OFFSET (AUDIO & VISUAL)";
    case PAGE_AUDIO:     return "CONFIGURACOES DE AUDIO";
    case PAGE_VIDEO:     return "CONFIGURACOES DE VIDEO";
    case PAGE_SAVES:     return "GERENCIAR SAVES (5 PERFIS)";
    case PAGE_SAVE_SLOT:
        snprintf(slot_hdr, sizeof slot_hdr, "SAVE DATA - SLOT %d%s",
                 g_save_sel_slot,
                 (g_save_sel_slot == popn_save_get_active_slot()) ? " (ATIVO)" : "");
        return slot_hdr;
    case PAGE_EXTRAS:    return "EXTRAS E EXPANSOES";
    }
    return "MENU";
}

static void format_item_value(const ov_item *it, char *buf, size_t cap) {
    buf[0] = '\0';
    if (it->action >= ACT_KBD_SLOT_BASE && it->action < ACT_KBD_SLOT_BASE + POPN_SLOT_COUNT) {
        int slot = it->action - ACT_KBD_SLOT_BASE;
        if (g_capture_slot == slot && !g_capture_hid) {
            snprintf(buf, cap, "[APERTE TECLA...]");
        } else {
            const char *kn = g_ov_cfg.kbd_slots[slot] > 0
                ? SDL_GetScancodeName((SDL_Scancode)g_ov_cfg.kbd_slots[slot]) : "none";
            snprintf(buf, cap, "%s", (kn && kn[0]) ? kn : "none");
        }
        return;
    }
    if (it->action >= ACT_HID_SLOT_BASE && it->action < ACT_HID_SLOT_BASE + POPN_SLOT_COUNT) {
        int slot = it->action - ACT_HID_SLOT_BASE;
        if (g_capture_slot == slot && g_capture_hid) {
            snprintf(buf, cap, "[APERTE BOTAO...]");
        } else {
            popn_input_format_hid_bind(g_ov_cfg.hid_slots[slot], buf, cap);
        }
        return;
    }
    if (it->action >= ACT_SAVE_SLOT_BASE && it->action < ACT_SAVE_SLOT_BASE + POPN_SAVE_SLOTS) {
        int s = it->action - ACT_SAVE_SLOT_BASE;
        const popn_save_slot_info *si = &g_save_info[s];
        if (!si->exists) {
            snprintf(buf, cap, "%s[Vazio]", si->is_active ? "* " : "");
        } else {
            snprintf(buf, cap, "%s%s [%s]",
                     si->is_active ? "* " : "",
                     si->player_name[0] ? si->player_name : "POPN",
                     si->is_full_unlock ? "100%" : "Normal");
        }
        return;
    }
    switch (it->action) {
    case ACT_ARCADE_MODE: {
        popn_arcade_mode m = popn_input_get_mode();
        snprintf(buf, cap, "< %s >", m == POPN_MODE_AUTO ? "AUTO" : m == POPN_MODE_FORCE_GAMEPLAY ? "GAMEPLAY" : "MENU");
        break;
    }
    case ACT_TOGGLE_ARCADE_KBD:
        snprintf(buf, cap, "< %s >", g_ov_cfg.arcade_keyboard ? "Ligado" : "Desligado");
        break;
    case ACT_TOGGLE_ARCADE_HID:
        snprintf(buf, cap, "< %s >", g_ov_cfg.arcade_hid ? "Ligado" : "Desligado");
        break;
    case ACT_AUDIO_OFFSET:
        snprintf(buf, cap, "< %+d ms >", g_ov_cfg.audio_offset_ms);
        break;
    case ACT_VISUAL_OFFSET:
        snprintf(buf, cap, "< %+d ms >", g_ov_cfg.visual_offset_ms);
        break;
    case ACT_KEY_TRIM:
        snprintf(buf, cap, "< %d ms >", g_ov_cfg.key_trim_ms);
        break;
    case ACT_MASTER_VOL:
        snprintf(buf, cap, "< %d%% >", g_ov_cfg.master_volume);
        break;
    case ACT_AUDIO_BUF:
        snprintf(buf, cap, "< %d ms >", g_ov_cfg.audio_buf_ms);
        break;
    case ACT_DISP_MODE: {
        int dm = psp_window_get_display_mode();
        snprintf(buf, cap, "< %s >", dm == 0 ? "Janela" : dm == 1 ? "Sem Borda" : "Tela Cheia");
        break;
    }
    case ACT_VSYNC:
        snprintf(buf, cap, "< %s >", g_ov_cfg.vsync ? "Ligado" : "Desligado");
        break;
    case ACT_SCALE_PLACEHOLDER:
        snprintf(buf, cap, "1x (PSP)");
        break;
    case ACT_LANG_PLACEHOLDER:
        snprintf(buf, cap, "Japones");
        break;
    case ACT_P1_PLACEHOLDER:
        snprintf(buf, cap, "Desativado");
        break;
    default:
        break;
    }
}

static void goto_page(ov_page p) {
    g_page = p;
    g_sel = 0;
    g_scroll = 0;
    g_capture_slot = -1;
    g_save_del_confirm = 0;
    if (p == PAGE_SAVES || p == PAGE_SAVE_SLOT) refresh_save_slots();
    bump_gen();
}

static void go_back(void) {
    if (g_capture_slot >= 0) {
        g_capture_slot = -1;
        set_status("Captura cancelada.");
        return;
    }
    if (g_page == PAGE_KEY_KBD || g_page == PAGE_KEY_HID) {
        goto_page(PAGE_CONTROLS);
    } else if (g_page == PAGE_SAVE_SLOT) {
        goto_page(PAGE_SAVES);
    } else if (g_page != PAGE_MAIN) {
        goto_page(PAGE_MAIN);
    } else {
        atomic_store(&g_open, 0);
        flush_cfg_to_disk();
        bump_gen();
    }
}

/* dir = -1 (Left), +1 (Right), 0 (Confirm/Enter); fast = Shift held (step 5 instead of 1) */
static void activate_item(const ov_item *it, int dir, int fast) {
    int step = fast ? 5 : 1;
    if (it->action >= ACT_KBD_SLOT_BASE && it->action < ACT_KBD_SLOT_BASE + POPN_SLOT_COUNT) {
        if (dir == 0) {
            g_capture_slot = it->action - ACT_KBD_SLOT_BASE;
            g_capture_hid = 0;
            set_status("Pressione a nova tecla no teclado (ESC cancela)...");
        }
        return;
    }
    if (it->action >= ACT_HID_SLOT_BASE && it->action < ACT_HID_SLOT_BASE + POPN_SLOT_COUNT) {
        if (dir == 0) {
            g_capture_slot = it->action - ACT_HID_SLOT_BASE;
            g_capture_hid = 1;
            set_status("Pressione o botao no controle arcade HID (ESC cancela)...");
        }
        return;
    }
    if (it->action >= ACT_SAVE_SLOT_BASE && it->action < ACT_SAVE_SLOT_BASE + POPN_SAVE_SLOTS) {
        if (dir == 0) {
            g_save_sel_slot = (it->action - ACT_SAVE_SLOT_BASE) + 1;
            goto_page(PAGE_SAVE_SLOT);
        }
        return;
    }
    if (it->action != ACT_SAVE_DELETE) g_save_del_confirm = 0;
    switch (it->action) {
    case ACT_RESUME:
        atomic_store(&g_open, 0);
        flush_cfg_to_disk();
        bump_gen();
        break;
    case ACT_GOTO_CONTROLS: goto_page(PAGE_CONTROLS); break;
    case ACT_GOTO_KEY_KBD:  goto_page(PAGE_KEY_KBD); break;
    case ACT_GOTO_KEY_HID:  goto_page(PAGE_KEY_HID); break;
    case ACT_GOTO_SYNC:     goto_page(PAGE_SYNC); break;
    case ACT_GOTO_AUDIO:    goto_page(PAGE_AUDIO); break;
    case ACT_GOTO_VIDEO:    goto_page(PAGE_VIDEO); break;
    case ACT_GOTO_SAVES:    goto_page(PAGE_SAVES); break;
    case ACT_GOTO_EXTRAS:   goto_page(PAGE_EXTRAS); break;
    case ACT_RESTART:
        if (dir == 0) {
            popn_overlay_request_restart();
        }
        break;
    case ACT_SAVE_SELECT:
        if (dir == 0) {
            if (popn_save_select_slot(g_save_sel_slot) == 0) {
                g_ov_cfg.active_save_slot = g_save_sel_slot;
                apply_cfg_live();
                popn_overlay_request_restart();
            } else {
                set_status("Erro ao carregar este slot.");
            }
        }
        break;
    case ACT_SAVE_CREATE_NORMAL:
    case ACT_SAVE_CREATE_FULL:
        if (dir == 0) {
            int full = (it->action == ACT_SAVE_CREATE_FULL) ? 1 : 0;
            if (popn_save_create_slot(g_save_sel_slot, full) == 0) {
                g_ov_cfg.active_save_slot = g_save_sel_slot;
                apply_cfg_live();
                popn_overlay_request_restart();
            } else {
                set_status("Erro ao criar save neste slot.");
            }
        }
        break;
    case ACT_SAVE_APPLY_FULL:
        if (dir == 0) {
            if (popn_save_apply_full_unlock(g_save_sel_slot) == 0) {
                if (g_save_sel_slot == popn_save_get_active_slot()) {
                    popn_overlay_request_restart();
                } else {
                    refresh_save_slots();
                    char msg[96];
                    snprintf(msg, sizeof msg, "Full Unlock (100%%) aplicado no Slot %d!", g_save_sel_slot);
                    set_status(msg);
                }
            } else {
                set_status("Erro ao aplicar Full Unlock.");
            }
        }
        break;
    case ACT_SAVE_DELETE:
        if (dir == 0) {
            if (!g_save_del_confirm) {
                g_save_del_confirm = 1;
                set_status("Aperte confirmar novamente para DELETAR o slot!");
                bump_gen();
            } else {
                popn_save_delete_slot(g_save_sel_slot);
                g_save_del_confirm = 0;
                refresh_save_slots();
                g_sel = 0;
                char msg[96];
                snprintf(msg, sizeof msg, "Slot %d deletado.", g_save_sel_slot);
                set_status(msg);
            }
        }
        break;
    case ACT_BACK:          go_back(); break;
    case ACT_QUIT:
        apply_cfg_live();
        flush_cfg_to_disk();
        atomic_store(&g_open, 0);
        psp_window_request_close();
        break;
    case ACT_ARCADE_MODE: {
        int m = (int)popn_input_get_mode();
        int delta = dir < 0 ? -1 : 1;
        m = (m + delta + 3) % 3;
        popn_input_set_mode((popn_arcade_mode)m);
        bump_gen();
        break;
    }
    case ACT_TOGGLE_ARCADE_KBD:
        g_ov_cfg.arcade_keyboard = !g_ov_cfg.arcade_keyboard;
        apply_cfg_live();
        break;
    case ACT_TOGGLE_ARCADE_HID:
        g_ov_cfg.arcade_hid = !g_ov_cfg.arcade_hid;
        apply_cfg_live();
        break;
    case ACT_RESET_CONTROLS: {
        popn_input_config def;
        popn_input_default_config(&def);
        memcpy(g_ov_cfg.kbd_slots, def.kbd_slots, sizeof def.kbd_slots);
        memcpy(g_ov_cfg.hid_slots, def.hid_slots, sizeof def.hid_slots);
        memcpy(g_ov_cfg.menu_map,  def.menu_map,  sizeof def.menu_map);
        g_ov_cfg.arcade_keyboard = def.arcade_keyboard;
        g_ov_cfg.arcade_hid = def.arcade_hid;
        apply_cfg_live();
        set_status("Controles restaurados para o padrao Pop'n!");
        break;
    }
    case ACT_AUDIO_OFFSET:
        if (dir != 0) {
            g_ov_cfg.audio_offset_ms += dir * step;
            if (g_ov_cfg.audio_offset_ms < -150) g_ov_cfg.audio_offset_ms = -150;
            if (g_ov_cfg.audio_offset_ms > 150)  g_ov_cfg.audio_offset_ms = 150;
            apply_cfg_live();
        }
        break;
    case ACT_VISUAL_OFFSET:
        if (dir != 0) {
            g_ov_cfg.visual_offset_ms += dir * step;
            if (g_ov_cfg.visual_offset_ms < -150) g_ov_cfg.visual_offset_ms = -150;
            if (g_ov_cfg.visual_offset_ms > 150)  g_ov_cfg.visual_offset_ms = 150;
            apply_cfg_live();
        }
        break;
    case ACT_KEY_TRIM:
        if (dir != 0) {
            g_ov_cfg.key_trim_ms += dir * step;
            if (g_ov_cfg.key_trim_ms < 0)  g_ov_cfg.key_trim_ms = 0;
            if (g_ov_cfg.key_trim_ms > 50) g_ov_cfg.key_trim_ms = 50;
            apply_cfg_live();
        }
        break;
    case ACT_RESET_SYNC:
        g_ov_cfg.audio_offset_ms = 0;
        g_ov_cfg.visual_offset_ms = 0;
        g_ov_cfg.key_trim_ms = 0;
        apply_cfg_live();
        set_status("Offsets zerados (0 ms).");
        break;
    case ACT_MASTER_VOL:
        if (dir != 0) {
            g_ov_cfg.master_volume += dir * step;
            if (g_ov_cfg.master_volume < 0)   g_ov_cfg.master_volume = 0;
            if (g_ov_cfg.master_volume > 100) g_ov_cfg.master_volume = 100;
            apply_cfg_live();
        }
        break;
    case ACT_AUDIO_BUF: {
        static const int bufs[3] = { 10, 16, 32 };
        int ci = g_ov_cfg.audio_buf_ms <= 10 ? 0 : g_ov_cfg.audio_buf_ms <= 16 ? 1 : 2;
        ci = (ci + (dir < 0 ? -1 : 1) + 3) % 3;
        g_ov_cfg.audio_buf_ms = bufs[ci];
        apply_cfg_live();
        set_status("Buffer WASAPI salvo (aplica ao reiniciar).");
        break;
    }
    case ACT_DISP_MODE: {
        int dm = psp_window_get_display_mode();
        dm = (dm + (dir < 0 ? -1 : 1) + 3) % 3;
        g_ov_cfg.display_mode = dm;
        psp_window_set_display_mode(dm);
        apply_cfg_live();
        break;
    }
    case ACT_VSYNC:
        g_ov_cfg.vsync = !g_ov_cfg.vsync;
        apply_cfg_live();
        set_status("VSync salvo (aplica ao reiniciar).");
        break;
    default:
        break;
    }
}

/* ---- Layout constants (480x272 logical space) ------------------------------ */
#define PANEL_X      22
#define PANEL_Y      10
#define PANEL_W      436
#define PANEL_H      252
#define LIST_Y       36
#define ROW_H        16
#define MAX_VIS_ROWS 8
#define HELP_Y       196
#define HELP_H       58

static int max_visible_rows(void) {
    /* Main menu has the anti-scam banner at y=156; Key Config pages have the 9B bar at y=174..192 */
    return (g_page == PAGE_MAIN || g_page == PAGE_KEY_KBD || g_page == PAGE_KEY_HID) ? 7 : MAX_VIS_ROWS;
}

static void ensure_sel_visible(void) {
    int vis = max_visible_rows();
    int cnt = page_item_count(g_page);
    if (g_sel < 0) g_sel = cnt - 1;
    if (g_sel >= cnt) g_sel = 0;
    if (g_sel < g_scroll) g_scroll = g_sel;
    if (g_sel >= g_scroll + vis) g_scroll = g_sel - vis + 1;
    if (g_scroll < 0) g_scroll = 0;
}

/* ---- Input handler (runs on SDL input thread when overlay is open) --------- */
static int overlay_input_cb(
    const uint8_t *ks, int ks_len,
    const psp_raw_joy_state *joys, int njoys,
    uint32_t traditional_buttons, uint32_t kbd_buttons)
{
    if (!atomic_load(&g_open)) return 0;

    /* 1. Compute live 9-button arcade mask (for visual feedback in Key Config) */
    uint32_t live9 = 0;
    for (int i = 0; i < 9; i++) {
        int sc = g_ov_cfg.kbd_slots[i];
        if (ks && sc > 0 && sc < ks_len && ks[sc]) live9 |= (1u << i);
        popn_hid_bind hb = g_ov_cfg.hid_slots[i];
        for (int j = 0; j < njoys; j++) {
            uint64_t bm = (uint64_t)joys[j].buttons_lo | ((uint64_t)joys[j].buttons_hi << 32);
            if (hb.kind == POPN_HID_BUTTON && hb.index >= 0 && hb.index < 64 && (bm & (1ULL << hb.index)))
                live9 |= (1u << i);
        }
    }
    if (live9 != g_live_9btn_mask) {
        g_live_9btn_mask = live9;
        if (g_page == PAGE_KEY_KBD || g_page == PAGE_KEY_HID) bump_gen();
    }

    /* 2. Key/HID capture mode */
    if (g_capture_slot >= 0) {
        if (!g_capture_hid && ks) {
            int limit = ks_len < 512 ? ks_len : 512;
            for (int sc = 4; sc < limit; sc++) {
                if (ks[sc] && !g_prev_ks[sc]) {
                    if (sc == SDL_SCANCODE_ESCAPE) {
                        g_capture_slot = -1;
                        set_status("Captura cancelada.");
                    } else if (sc != SDL_SCANCODE_F9 && sc != SDL_SCANCODE_F11 && sc != SDL_SCANCODE_F12) {
                        g_ov_cfg.kbd_slots[g_capture_slot] = sc;
                        g_capture_slot = -1;
                        apply_cfg_live();
                        set_status("Tecla salva em controls.cfg!");
                    }
                    break;
                }
            }
            memcpy(g_prev_ks, ks, (size_t)limit);
            return 1;
        }
        if (g_capture_hid && njoys > 0) {
            uint64_t all_b = 0;
            uint8_t  all_h = 0;
            for (int j = 0; j < njoys; j++) {
                all_b |= (uint64_t)joys[j].buttons_lo | ((uint64_t)joys[j].buttons_hi << 32);
                all_h |= joys[j].hat0;
            }
            uint64_t new_b = all_b & ~g_prev_hid_btns;
            uint8_t  new_h = all_h & (uint8_t)~g_prev_hid_hat;
            if (new_b) {
                for (int b = 0; b < 64; b++) {
                    if (new_b & (1ULL << b)) {
                        g_ov_cfg.hid_slots[g_capture_slot].kind = POPN_HID_BUTTON;
                        g_ov_cfg.hid_slots[g_capture_slot].index = b;
                        g_capture_slot = -1;
                        apply_cfg_live();
                        set_status("Botao HID salvo em controls.cfg!");
                        break;
                    }
                }
            } else if (new_h) {
                popn_hid_bind_kind hk = POPN_HID_NONE;
                if (new_h & SDL_HAT_UP) hk = POPN_HID_HAT_UP;
                else if (new_h & SDL_HAT_DOWN) hk = POPN_HID_HAT_DOWN;
                else if (new_h & SDL_HAT_LEFT) hk = POPN_HID_HAT_LEFT;
                else if (new_h & SDL_HAT_RIGHT) hk = POPN_HID_HAT_RIGHT;
                if (hk != POPN_HID_NONE) {
                    g_ov_cfg.hid_slots[g_capture_slot].kind = hk;
                    g_ov_cfg.hid_slots[g_capture_slot].index = 0;
                    g_capture_slot = -1;
                    apply_cfg_live();
                    set_status("Hat HID salvo em controls.cfg!");
                }
            }
            g_prev_hid_btns = all_b;
            g_prev_hid_hat = all_h;
            return 1;
        }
        return 1;
    }

    if (ks) {
        int limit = ks_len < 512 ? ks_len : 512;
        memcpy(g_prev_ks, ks, (size_t)limit);
    }

    int fine = (ks && ((SDL_SCANCODE_LSHIFT < ks_len && ks[SDL_SCANCODE_LSHIFT]) ||
                       (SDL_SCANCODE_RSHIFT < ks_len && ks[SDL_SCANCODE_RSHIFT])));

    /* 3. Keyboard / Traditional Pad / Arcade navigation (100% mouse-free) */
    uint32_t nav = traditional_buttons | kbd_buttons;
    for (int i = 0; i < 9; i++) {
        if (live9 & (1u << i)) nav |= g_ov_cfg.menu_map[i];
    }
    if (ks) {
        if (SDL_SCANCODE_UP < ks_len && ks[SDL_SCANCODE_UP])         nav |= POPN_BTN_UP;
        if (SDL_SCANCODE_DOWN < ks_len && ks[SDL_SCANCODE_DOWN])     nav |= POPN_BTN_DOWN;
        if (SDL_SCANCODE_LEFT < ks_len && ks[SDL_SCANCODE_LEFT])     nav |= POPN_BTN_LEFT;
        if (SDL_SCANCODE_RIGHT < ks_len && ks[SDL_SCANCODE_RIGHT])   nav |= POPN_BTN_RIGHT;
        if (SDL_SCANCODE_RETURN < ks_len && ks[SDL_SCANCODE_RETURN]) nav |= POPN_BTN_CIRCLE;
        if (SDL_SCANCODE_SPACE < ks_len && ks[SDL_SCANCODE_SPACE])   nav |= POPN_BTN_CIRCLE;
        if (SDL_SCANCODE_BACKSPACE < ks_len && ks[SDL_SCANCODE_BACKSPACE]) nav |= POPN_BTN_CROSS;
    }

    uint32_t now = SDL_GetTicks();
    uint32_t pressed = nav & ~g_prev_nav_bits;
    /* Allow key repeat for directional keys after 350 ms initial delay, then every 110 ms.
     * Use signed delta (int32_t) to avoid unsigned underflow when g_repeat_ticks is in the future! */
    if (!pressed && (nav & (POPN_BTN_UP | POPN_BTN_DOWN | POPN_BTN_LEFT | POPN_BTN_RIGHT))) {
        if ((int32_t)(now - g_repeat_ticks) >= 0) {
            pressed = nav & (POPN_BTN_UP | POPN_BTN_DOWN | POPN_BTN_LEFT | POPN_BTN_RIGHT);
            g_repeat_ticks = now + 110;
        }
    } else if (pressed) {
        g_repeat_ticks = now + 350;
    }
    g_prev_nav_bits = nav;

    if (pressed & POPN_BTN_UP) {
        g_sel--;
        ensure_sel_visible();
        bump_gen();
    } else if (pressed & POPN_BTN_DOWN) {
        g_sel++;
        ensure_sel_visible();
        bump_gen();
    } else if (pressed & POPN_BTN_LEFT) {
        ov_item it = get_page_item(g_page, g_sel);
        if (it.adjustable) activate_item(&it, -1, fine);
    } else if (pressed & POPN_BTN_RIGHT) {
        ov_item it = get_page_item(g_page, g_sel);
        if (it.adjustable) activate_item(&it, 1, fine);
    } else if (pressed & POPN_BTN_CIRCLE) {
        ov_item it = get_page_item(g_page, g_sel);
        activate_item(&it, 0, fine);
    } else if (pressed & POPN_BTN_CROSS) {
        go_back();
    }

    return 1;
}

/* ---- Overlay renderer (called on present thread by psprecomp) -------------- */
static uint64_t overlay_gen_cb(void) {
    /* Return nonzero 1 when closed so Vulkan direct present caches the empty
     * layer (g_ov_gen_done == 1) and skips overlay work completely every frame! */
    if (!atomic_load(&g_open)) return 1;
    uint64_t g = atomic_load(&g_gen);
    return g >= 2 ? g : 2;
}

static int overlay_draw_cb(uint32_t *px, int w, int h) {
    if (!atomic_load(&g_open)) return 0;

    ov_canvas c = { px, w, h, w >= 480 ? w / 480 : 1 };

    /* 1. Dim backdrop over game */
    fill_rect(&c, 0, 0, 480, 272, rgba(8, 10, 18, 185));

    /* 2. Main panel */
    fill_rect(&c, PANEL_X, PANEL_Y, PANEL_W, PANEL_H, rgba(22, 26, 38, 240));
    draw_border(&c, PANEL_X, PANEL_Y, PANEL_W, PANEL_H, rgba(90, 140, 220, 255));

    /* 3. Header bar */
    fill_rect(&c, PANEL_X + 1, PANEL_Y + 1, PANEL_W - 2, 20, rgba(35, 52, 85, 255));
    draw_text(&c, PANEL_X + 10, PANEL_Y + 7, page_title(g_page), rgba(245, 248, 255, 255));
    draw_text_right(&c, PANEL_X + PANEL_W - 8, PANEL_Y + 7, "ESC: Voltar", rgba(170, 200, 240, 255));

    /* 4. Menu items */
    int cnt = page_item_count(g_page);
    int vis = max_visible_rows();
    for (int r = 0; r < vis && (g_scroll + r) < cnt; r++) {
        int idx = g_scroll + r;
        ov_item it = get_page_item(g_page, idx);
        int ry = LIST_Y + r * ROW_H;
        int is_sel = (idx == g_sel);

        if (is_sel) {
            fill_rect(&c, PANEL_X + 8, ry, PANEL_W - 16, ROW_H - 1, rgba(58, 96, 165, 235));
            draw_border(&c, PANEL_X + 8, ry, PANEL_W - 16, ROW_H - 1, rgba(130, 185, 255, 255));
        } else {
            fill_rect(&c, PANEL_X + 8, ry, PANEL_W - 16, ROW_H - 1, rgba(30, 35, 50, 180));
        }

        /* Color dot on 9-button slots */
        int text_x = PANEL_X + 16;
        int slot_idx = -1;
        if (it.action >= ACT_KBD_SLOT_BASE && it.action < ACT_KBD_SLOT_BASE + 9)
            slot_idx = it.action - ACT_KBD_SLOT_BASE;
        else if (it.action >= ACT_HID_SLOT_BASE && it.action < ACT_HID_SLOT_BASE + 9)
            slot_idx = it.action - ACT_HID_SLOT_BASE;
        if (slot_idx >= 0) {
            fill_rect(&c, PANEL_X + 14, ry + 3, 8, 9, k_popn_colors[slot_idx]);
            draw_border(&c, PANEL_X + 14, ry + 3, 8, 9, rgba(10, 10, 15, 255));
            text_x = PANEL_X + 26;
        }

        uint32_t label_col = is_sel ? rgba(255, 255, 255, 255) : rgba(210, 220, 235, 255);
        draw_text(&c, text_x, ry + 4, it.label, label_col);

        char val[64];
        format_item_value(&it, val, sizeof val);
        if (val[0]) {
            uint32_t val_col = is_sel ? rgba(255, 235, 130, 255) : rgba(165, 210, 255, 255);
            draw_text_right(&c, PANEL_X + PANEL_W - 16, ry + 4, val, val_col);
        }
    }

    /* Scrollbar indicator if list has more items than visible rows */
    if (cnt > vis) {
        int sb_x = PANEL_X + PANEL_W - 6;
        int sb_h = vis * ROW_H;
        fill_rect(&c, sb_x, LIST_Y, 3, sb_h, rgba(40, 48, 65, 220));
        int thumb_h = (sb_h * vis) / cnt;
        if (thumb_h < 10) thumb_h = 10;
        int thumb_y = LIST_Y + ((sb_h - thumb_h) * g_scroll) / (cnt - vis);
        fill_rect(&c, sb_x, thumb_y, 3, thumb_h, rgba(130, 185, 255, 255));
    }

    /* 5. Main menu free/anti-scam notice OR Live 9-button arcade light-up bar */
    if (g_page == PAGE_MAIN) {
        fill_rect(&c, PANEL_X + 8, 156, PANEL_W - 16, 34, rgba(52, 24, 24, 230));
        draw_border(&c, PANEL_X + 8, 156, PANEL_W - 16, 34, rgba(220, 110, 90, 255));
        draw_text(&c, PANEL_X + 14, 161, "AVISO: Este projeto e 100% GRATUITO (open-source).", rgba(255, 220, 130, 255));
        draw_text(&c, PANEL_X + 14, 174, "Se voce comprou este jogo/recomp, voce foi enganado!", rgba(255, 190, 180, 255));
    } else if (g_page == PAGE_KEY_KBD || g_page == PAGE_KEY_HID) {
        int by = 172;
        draw_text(&c, PANEL_X + 10, by + 5, "Teste 9B:", rgba(180, 195, 220, 255));
        for (int i = 0; i < 9; i++) {
            int bx = PANEL_X + 74 + i * 38;
            int lit = (g_live_9btn_mask & (1u << i)) != 0;
            uint32_t col = k_popn_colors[i];
            if (!lit) {
                /* Dim unpressed buttons */
                uint8_t r = (uint8_t)(((col & 0xFFu) * 90u) / 255u);
                uint8_t g = (uint8_t)((((col >> 8) & 0xFFu) * 90u) / 255u);
                uint8_t b = (uint8_t)((((col >> 16) & 0xFFu) * 90u) / 255u);
                col = rgba(r, g, b, 220);
            }
            fill_rect(&c, bx, by + 2, 32, 14, col);
            draw_border(&c, bx, by + 2, 32, 14, lit ? rgba(255, 255, 255, 255) : rgba(60, 70, 90, 255));
            char num[4];
            snprintf(num, sizeof num, "%d", i + 1);
            draw_text(&c, bx + 13, by + 6, num, lit ? rgba(15, 15, 20, 255) : rgba(220, 220, 230, 255));
        }
    }

    /* 6. Contextual Help Box (always shown for hovered/selected item) */
    fill_rect(&c, PANEL_X + 8, HELP_Y, PANEL_W - 16, HELP_H, rgba(15, 20, 32, 245));
    draw_border(&c, PANEL_X + 8, HELP_Y, PANEL_W - 16, HELP_H, rgba(80, 130, 200, 255));

    ov_item cur = get_page_item(g_page, g_sel);
    const char *help_hdr = "AJUDA:";
    if (g_status_msg[0] && (SDL_GetTicks() - g_status_ticks) < 3500) {
        draw_text(&c, PANEL_X + 14, HELP_Y + 5, g_status_msg, rgba(130, 245, 150, 255));
    } else {
        draw_text(&c, PANEL_X + 14, HELP_Y + 5, help_hdr, rgba(130, 190, 255, 255));
        draw_text(&c, PANEL_X + 56, HELP_Y + 5, cur.label, rgba(255, 240, 160, 255));
    }
    draw_text_wrapped(&c, PANEL_X + 14, HELP_Y + 17, 68, 4, cur.help, rgba(215, 225, 240, 255));

    return 1;
}

/* ---- Public API ------------------------------------------------------------ */

void popn_overlay_init(const char *controls_cfg_path) {
    if (controls_cfg_path && controls_cfg_path[0]) {
        snprintf(g_cfg_path, sizeof g_cfg_path, "%s", controls_cfg_path);
    }
    popn_input_get_config(&g_ov_cfg);
    psp_audio_set_master_volume(g_ov_cfg.master_volume);
    psp_audio_set_bgm_offset_ms(g_ov_cfg.audio_offset_ms);
    psp_audio_set_key_trim_ms(g_ov_cfg.key_trim_ms);
    atomic_store(&g_visual_offset_ms, g_ov_cfg.visual_offset_ms);

    psp_window_set_overlay(overlay_draw_cb);
    psp_window_set_overlay_gen(overlay_gen_cb);
    popn_input_set_overlay_hook(overlay_input_cb);
}

void popn_overlay_on_escape(void) {
    if (!atomic_load(&g_open)) {
        popn_input_get_config(&g_ov_cfg);
        g_page = PAGE_MAIN;
        g_sel = 0;
        g_scroll = 0;
        g_capture_slot = -1;
        g_prev_nav_bits = 0xFFFFFFFFu; /* avoid accidental trigger on open */
        atomic_store(&g_open, 1);
        bump_gen();
    } else {
        go_back();
    }
}

int popn_overlay_is_open(void) {
    return atomic_load(&g_open) != 0;
}

int popn_overlay_get_visual_offset_ms(void) {
    return atomic_load(&g_visual_offset_ms);
}

int popn_overlay_restart_requested(void) {
    return atomic_load(&g_restart_req);
}

void popn_overlay_request_restart(void) {
    apply_cfg_live();
    flush_cfg_to_disk();
    atomic_store(&g_restart_req, 1);
    atomic_store(&g_open, 0);
    bump_gen();
    psp_window_request_close();
}

#define POPN_VISUAL_BASE_OFFSET_MS (-9)

uint32_t popn_overlay_apply_visual_offset(uint32_t song_ms) {
    /* Calibrated Pop'n baseline: -9 ms visual baked in as the new 0 ms reference. */
    int off = atomic_load_explicit(&g_visual_offset_ms, memory_order_relaxed) + POPN_VISUAL_BASE_OFFSET_MS;
    if (off == 0) return song_ms;
    int64_t adj = (int64_t)(int32_t)song_ms + (int64_t)off;
    if (adj < 0) adj = 0;
    return (uint32_t)adj;
}

/* ---- Self-tests (--test-overlay) ------------------------------------------- */

int popn_overlay_run_self_tests(void) {
    int pass = 0, fail = 0;
    #define OV_CHECK(cond, msg) do { \
        if (cond) { pass++; } \
        else { fail++; fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__); } \
    } while (0)

    popn_input_default_config(&g_ov_cfg);
    popn_input_update_config(&g_ov_cfg);
    snprintf(g_cfg_path, sizeof g_cfg_path, "work/_test_overlay_controls.cfg");

    /* 1. Escape opens overlay on Main Menu */
    atomic_store(&g_open, 0);
    popn_overlay_on_escape();
    OV_CHECK(popn_overlay_is_open() == 1, "Esc opens overlay");
    OV_CHECK(g_page == PAGE_MAIN && g_sel == 0, "Overlay starts at Main Menu item 0");

    /* 2. Every menu item across all pages has non-empty help text */
    for (int p = PAGE_MAIN; p <= PAGE_EXTRAS; p++) {
        int cnt = page_item_count((ov_page)p);
        OV_CHECK(cnt > 0, "Page has items");
        for (int i = 0; i < cnt; i++) {
            ov_item it = get_page_item((ov_page)p, i);
            OV_CHECK(it.help && strlen(it.help) > 15, "Item has contextual help text");
        }
    }

    /* 3. Audio Offset & Visual Offset adjust independently (1 by default, 5 with Shift) */
    goto_page(PAGE_SYNC);
    ov_item aud = get_page_item(PAGE_SYNC, 0);
    ov_item vis = get_page_item(PAGE_SYNC, 1);
    activate_item(&aud, +1, 0); /* +1 ms */
    activate_item(&aud, +1, 1); /* +5 ms -> +6 ms */
    activate_item(&vis, -1, 0); /* -1 ms */
    OV_CHECK(g_ov_cfg.audio_offset_ms == 6, "Audio Offset increments independently (+6 ms)");
    OV_CHECK(g_ov_cfg.visual_offset_ms == -1, "Visual Offset decrements by 1 (-1 ms)");
    OV_CHECK(psp_audio_get_bgm_offset_ms() == 6, "Audio Offset propagates live to audio_hist");
    OV_CHECK(popn_overlay_get_visual_offset_ms() == -1, "Visual Offset propagates live");
    OV_CHECK(popn_overlay_apply_visual_offset(1000) == 990, "Visual Offset -1ms + (-9ms base) shifts 1000ms -> 990ms");
    OV_CHECK(popn_overlay_apply_visual_offset(0) == 0, "Visual Offset clamps >= 0 (no underflow)");
    atomic_store(&g_visual_offset_ms, 0);
    OV_CHECK(popn_overlay_apply_visual_offset(1000) == 991, "Visual Offset 0ms applies calibrated -9ms base (1000ms -> 991ms)");
    atomic_store(&g_visual_offset_ms, 20);
    OV_CHECK(popn_overlay_apply_visual_offset(1000) == 1011, "Visual Offset +20ms + (-9ms base) shifts 1000ms -> 1011ms");
    atomic_store(&g_visual_offset_ms, -1);

    /* 4. Master volume adjusts by 1% and clamps 0..100 */
    goto_page(PAGE_AUDIO);
    ov_item vol = get_page_item(PAGE_AUDIO, 0);
    activate_item(&vol, -1, 0); /* 99% */
    OV_CHECK(g_ov_cfg.master_volume == 99 && psp_audio_get_master_volume() == 99, "Master volume updates live by 1% (99%)");

    /* 5. Config save + reload roundtrip preserves offsets and volume */
    flush_cfg_to_disk();
    popn_input_config reloaded;
    int bad = popn_input_load_config(&reloaded, g_cfg_path, 0);
    OV_CHECK(bad == 0, "Saved controls.cfg reloads with 0 invalid entries");
    OV_CHECK(reloaded.audio_offset_ms == 6 && reloaded.visual_offset_ms == -1 && reloaded.master_volume == 99,
             "Roundtrip preserves audio_offset_ms, visual_offset_ms, master_volume");

    /* 6. Software renderer draws overlay cleanly onto 480x272 RGBA8 buffer */
    uint32_t *fb = (uint32_t *)calloc(480 * 272, sizeof(uint32_t));
    int drawn = overlay_draw_cb(fb, 480, 272);
    uint64_t nonzero = 0;
    for (int i = 0; i < 480 * 272; i++) if (fb[i] != 0) nonzero++;
    free(fb);
    OV_CHECK(drawn == 1 && nonzero > 50000, "Overlay renders onto 480x272 RGBA8 buffer");

    /* 7. Escape goes back to Main then closes */
    popn_overlay_on_escape();
    OV_CHECK(g_page == PAGE_MAIN && popn_overlay_is_open() == 1, "Esc from submenu returns to Main");
    popn_overlay_on_escape();
    OV_CHECK(popn_overlay_is_open() == 0, "Esc from Main closes overlay");

    /* 8. Save Manager (5 slots, Full Unlock, MSICON.pak MapInit.arc auto-populate) */
    OV_CHECK(popn_save_run_self_tests() == 0, "Save Manager 5-slot + Full Unlock + MapInit.arc self-tests pass");

    remove(g_cfg_path);
    fprintf(stdout, "popn_overlay self-tests: %d passed, %d failed\n", pass, fail);
    return fail == 0 ? 0 : 1;
    #undef OV_CHECK
}
