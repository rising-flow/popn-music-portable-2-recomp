# Pop'n Music Portable 2 Recomp — Guia do Overlay In-Game (`Esc`)

> Documento técnico conciso e autocontido para a implementação do **Menu Overlay In-Game**, **Key Config**, **Audio/Visual Offset separados** e **Áudio/Vídeo**. Substitui a necessidade de carregar o `RECOMP_GUIDE.md` completo nas próximas conversas.

---

## 1. Contexto Técnico Essencial (Resumo do `RECOMP_GUIDE.md`)

- **Projeto:** Pop'n Music Portable 2 (`ULJM05959`, Windows x64, runtime `refs/psprecomp`).
- **Checkpoint Git base:** `64e18bc` (MVP Windows x64 + Controle Duplo + ajustes de navegação arcade, 34/34 testes OK).
- **Build e Testes:**
  - Compilar: `python scripts/build_popn2.py` → gera `build/game/popn2-game.exe` (e copia `controls.cfg`/`keymap.txt`).
  - Testes de controle: `.\build\game\popn2-game.exe --test-controls` (34/34 OK).
- **Arquitetura de Input ([game/popn_input.c](game/popn_input.c), [controls.cfg](controls.cfg)):**
  - Polling SDL roda em `refs/psprecomp/src/window.c` (`SDL_Delay(1)` → `psp_ctrl_set_ex`), interceptado via `psp_window_set_input_hook`.
  - Joystick tradicional (`SDL_GameController`) = 1:1 PSP; Teclado `CFVGBHNJM` + controle arcade HID bruto (`SDL_Joystick`) = camada unificada de 9 botões.
  - Navegação de menu Arcade: Vermelho(`B`)=`○`, Azuis(`G`/`H`)=`Up`/`Down`, Verdes(`V`/`N`)=`Left`/`Right`, Amarelos(`F`/`J`)=`L`/`R`, Branco E(`C`)=`×`, Branco D(`M`)=`△`.
- **Detecção de Cena na RAM (`ULJM05959`):**
  - `0x001328B0` = ponteiro da cena ativa; `*(cena+40)` = vtable (`0x000F6F18` = Ritmo/Gameplay).
  - `*(cena+0)` = estado (`4` = tocando); `*(cena+260)` = status do ritmo (`+4` pausa, `+12` fase `1..3`).
  - Key Config viva do jogo em RAM: `0x000F40E8`.
- **Arquitetura de Áudio & Relógio do Chart:**
  - `ch1` (`sceAtrac3plus`, blocos `2048` samples): BGM; pacing em [audio_hist.c](refs/psprecomp/src/hle/audio_hist.c) (`r->block + g_dev_samples = 2304` frames).
  - `ch2` (`sceSasCore`, blocos `256` samples): *keysounds*; latência média ~`12,1 ms` (`EMOTIONALSENSE_KEY_TRIM`, `EMOTIONALSENSE_AUDIO_BUF_MS=16`).
  - Relógio do chart (`280($s0)`): avança quando `sceAudioOutputPannedBlocking(ch1)` retorna; posição visual das notas e janela de *judgement* derivam dele.
- **API de Overlay já existente em [window.h](refs/psprecomp/include/psprecomp/window.h):**
  - `psp_window_set_overlay(psp_overlay_fn)` — desenha RGBA8 (`0xAABBGGRR`) sobre o frame apresentado (`w x h`, múltiplo de `480x272`).
  - `psp_window_set_overlay_gen(psp_overlay_gen_fn)` — evita re-upload na GPU quando o overlay não mudou.
  - `psp_window_take_escape()` — captura `Esc` (usado para abrir/fechar o overlay em vez de encerrar direto).

---

## 2. Requisitos do Overlay In-Game (`Esc`)

- **Abertura/Fechamento:** `Esc` abre e fecha o overlay a qualquer momento (evita sair do jogo por acidente; **Sair do Jogo** fica no menu). Enquanto aberto, o input do jogo é silenciado.
- **Navegação:** Mouse (hover + clique), Teclado (setas/Enter/Esc), Controle Tradicional e Controle Arcade.
- **Caixa de Ajuda Contextual:** ao passar o mouse (ou selecionar com teclado/controle) em qualquer opção, uma caixa dedicada explica **o que a opção faz** + **um exemplo prático de uso**.
- **Design:** simples, limpo e legível (refinamento estético ficará para depois da validação funcional).
- **Menus:**
  1. **Menu Principal:** Continuar, Controles, Sincronia / Offset, Áudio, Vídeo, Extras, Sair do Jogo.
  2. **Controles (Key Config):** remapeamento interativo dos 9 botões (Teclado e HID Arcade `bN`), indicador visual ao vivo das 9 cores, override `AUTO`/`GAMEPLAY`/`MENU`, toggles de Teclado/HID, restaurar padrões.
  3. **Sincronia / Offset:** **Audio Offset (`ms`)** e **Visual Offset (`ms`)** independentes (`-150` a `+150 ms`), **Keysound Trim (`ms`)**, zerar offsets.
  4. **Áudio:** Volume Master (`0–100%`), Buffer WASAPI (`10`/`16`/`32 ms`).
  5. **Vídeo:** Modo de Tela (Janela / Sem Borda / Tela Cheia), VSync (Ligado/Desligado), Escala Interna (placeholder), Filtro (placeholder).
  6. **Extras:** Idioma/Tradução e Pack Portable 1 (placeholders para backlog).

---

## 3. Plano de Execução em Blocos

### Bloco 1 — Núcleo do Overlay + Menu Principal + Caixa de Ajuda + Mouse — **CONCLUÍDO**
- [x] Expor estado do mouse normalizado (`480x272` considerando *letterbox*) e troca de modo de tela em `window.c` / `window.h`.
- [x] Criar [game/popn_overlay.c](game/popn_overlay.c) e [game/popn_overlay.h](game/popn_overlay.h) com renderizador RGBA8, fonte 5×7, barras de seleção, sliders e **caixa de ajuda contextual** (descrição + exemplo prático no hover do mouse e na navegação por teclado/controle).
- [x] Integrar em [game/host.c](game/host.c) e [game/popn_input.c](game/popn_input.c): `Esc` alterna o overlay; enquanto aberto, silencia o input para o jogo.

### Bloco 2 — Key Config Interativo + Persistência em `controls.cfg` — **CONCLUÍDO**
- [x] Captura interativa de tecla (Teclado) e botão/hat (HID Arcade) para os 9 botões + Start/Select.
- [x] Indicador visual ao vivo das 9 cores Pop'n acendendo ao pressionar.
- [x] Salvar e recarregar `controls.cfg` automaticamente (`[general]`, `[arcade_keyboard]`, `[arcade_hid]`, `[arcade_menu]`, `[sync]`, `[audio]`, `[video]`).
- [x] **Audio Offset (`ms`)**, **Keysound Trim (`ms`)**, **Volume Master (`0–100%`)** e **Modo de Tela** já ativos em tempo real; **Buffer WASAPI** e **VSync** salvos e aplicados no boot.
- [x] Suíte de testes `--test-overlay`: **73 passed, 0 failed** (`--test-controls`: **34 passed, 0 failed**).

### Bloco 3 — Hook do Visual Offset na Pista de Notas + Refinamento — **CONCLUÍDO**
- [x] Localizados os 3 pontos de leitura do relógio visual em ms (`*(rhythm_status + 680)`) em `work/gen/`:
  - `0x0006B384` (`popn2_funcs_054.c`): spawn de barras de compasso.
  - `0x0006C1B0` (`popn2_funcs_055.c`): atualização da posição visual Y dos *pop-kuns*.
  - `0x00074494` (`popn2_funcs_058.c`): cálculo inicial da posição visual Y da nota.
  - Relógio de *judgement* (`0x000764C8` em `popn2_funcs_059.c`) mantido **intocado** → **Audio Offset** e **Visual Offset** 100% independentes com a mesma convenção de sinal (`+ms` compensa atraso de saída do PC).
- [x] Hook idempotente automatizado em [scripts/build_popn2.py](scripts/build_popn2.py).
- [x] Corrigido *key-repeat* (underflow `uint32_t`), passo de `1` em `1` (`Shift` = `5`), aviso anti-golpe na tela principal e cache de geração Vulkan (`gen=1` quando fechado) eliminando queda de frames ao sair do overlay.
- [x] **Calibração base incorporada como novo `0 ms / 0 ms`:** `+9 ms` de áudio (`audio_hist.c`) e `-9 ms` de vídeo (`popn_overlay.c`) aplicados como referência padrão interna (ajustes do usuário no Overlay somam a partir daí).
- [x] Atualizado [scripts/patches/psprecomp-popn2.patch](scripts/patches/psprecomp-popn2.patch).
- [x] Testes: `--test-overlay` **76 passed, 0 failed**; `--test-controls` **34 passed, 0 failed**.

### Bloco 4 — Gerenciador de Saves (5 Perfis + Full Unlock 100%) — **CONCLUÍDO**
- [x] Nova aba **`Gerenciar Saves (5)`** no Menu Principal do Overlay (`Esc`), controlada 100% via teclado/joystick/arcade (sem mouse).
- [x] Módulo [game/popn_save.h](game/popn_save.h) / [game/popn_save.c](game/popn_save.c) com 5 slots independentes (`POP2DAT_slot1..5`, slot ativo salvo em `[save] active_slot` no `controls.cfg`).
- [x] Ações por slot: **Criar Novo Save (Normal)**, **Criar Save Full Unlock (100%)**, **Usar / Carregar este Slot** (com *hot-reload* em RAM `0x00133C70`), **Aplicar Full Unlock (100%)** em save existente e **Deletar** (confirmação em 2 toques).
- [x] Auto-população garantida dos 6 mapas do Party Mode (`MSICON.pak → MapInit.arc`) em qualquer save novo, carregado ou salvo pelo jogo.
- [x] Testes: `--test-overlay` **90 passed, 0 failed**; `--test-controls` **34 passed, 0 failed**.
