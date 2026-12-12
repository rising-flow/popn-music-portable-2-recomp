# Guia de Memória & Arquitetura — Pop'n Music Portable 1 & 2 Recomp

Este documento é a **memória viva** do projeto de recompilação estática (*static recompilation*) de **Pop'n Music Portable 1** e **Pop'n Music Portable 2** (PSP) para **Windows x64** e **Android (arm64)**, fazendo **um jogo de cada vez** (começando pelo Pop'n Music Portable 1).

> **Regra Legal (BYOD — Bring Your Own Disc):**
> Nenhum arquivo extraído das ISOs, nenhum `EBOOT.BIN` descriptografado, nenhum código C gerado a partir do executável do jogo e nenhum binário compilado do jogo devem ser commitados no repositório ou redistribuídos. Tudo o que deriva da ISO permanece estritamente local.

---

## 1. Jogos-Alvo e Estratégia

| Ordem | Jogo | Serial / Game ID | Observações Conhecidas |
| :--- | :--- | :--- | :--- |
| **1º (Atual)** | **Pop'n Music Portable 2** | `ULJM05959` (UMD JP v1.00 — ISO presente em `isos/`) | Alvo inicial escolhido. **MVP:** rodar nativamente no Windows x64 fiel ao original (sem melhorias gráficas/regras por enquanto), com **teclado configurável** para navegar e jogar. |
| **2º (Futuro)** | **Pop'n Music Portable 1** | `ULJM05605` (UMD JP — `.zip` ignorado por enquanto) | Ficará para depois que o Pop'n Music Portable 2 estiver rodando bem. |

**Ordem de execução por plataforma (Pop'n Music Portable 2):**
1. **Ambiente portátil (Fase 0):** tudo isolado em `.venv/` e `tools/` dentro desta pasta.
2. **Análise estática (Fase 1):** extrair a ISO, descriptografar `EBOOT.BIN`, verificar relocações e mapear 100% dos imports de firmware.
3. **Bring-up Windows x64 MVP (Fase 2):** fazer o jogo abrir, passar pelos menus, tocar áudio e rodar jogável fiel ao original, com mapeamento de teclado configurável (arquivo de config/keymap).
4. **Polimento Windows x64 (Fase 3 — depois do MVP):** melhorias opcionais que você quiser no futuro (resolução interna, sync fino, update v1.02, DLC).
5. **Port Android arm64 (Fase 4):** cross-compilação NDK + controles touch de 5/7/9 botões.

---

## 2. Anatomia da Referência: Como o `emotionalsense-p3` Funciona

O repositório de referência [burnermanx/emotionalsense-p3](https://github.com/burnermanx/emotionalsense-p3) (clonado localmente em [refs/emotionalsense-p3](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3)) realizou a recompilação estática de *DJMAX Portable 3* (outro jogo rítmico de PSP!) para Windows, Linux e Android.

Ele é construído sobre o fork [burnermanx/psprecomp](https://github.com/burnermanx/psprecomp) (clonado em [refs/psprecomp](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/psprecomp)), derivado de `sp00nznet/psprecomp` (licença MIT).

### 2.1 Divisão de Responsabilidades (CPU vs Periféricos)
Como em todo projeto de recompilação estática de PSP:
- **CPU Allegrex (MIPS32r2 + FPU + VFPU):** traduzida *ahead-of-time* (AOT) para código C11 pelo `allegrexrecomp`.
- **Memória do PSP:** alocação plana no host (`Scratchpad 16 KB`, `VRAM 2 MB`, `RAM 32 MB`) com máscara de espelhamento de cache (`& 0x3FFFFFFF`).
- **Firmware PSP (`sceKernel`, `sceIo`, `sceCtrl`, `sceDisplay`, `sceAudio`, `sceSas`, etc.):** implementados como **HLE** (*High-Level Emulation*) em C dentro da biblioteca estática `libpsprecomp.a` e complementados na camada do jogo.
- **GPU GE (*Graphics Engine*):** emulada como periférico processador de *display lists* (`sceGe`), com backend **Vulkan** (suporte a resolução interna 1x–8x, *direct present* sem readback no Android, cache de hash de texturas, pacotes de texturas) e fallback **Software**.

### 2.2 Por que o fork `burnermanx/psprecomp` é excelente para jogos rítmicos
Além do `psprecomp` original, o fork de `burnermanx` já resolveu problemas críticos que afetam diretamente jogos rítmicos de PSP:
1. **Recompilador mais robusto:** recupera nomes de seções zeradas em EBOOTs comerciais, carrega múltiplos segmentos `PT_LOAD` (`.text` + `.data`), evita quebrar pares `jal` + *delay slot*, suporta `--extern <ADDR>` para isolar funções que serão interceptadas com `-Wl,--wrap`.
2. **Threads reais + Preempção (`PSPRECOMP_REAL_THREADS=ON`):** threads do guest rodam como threads reais do host coordenadas por um *baton* cooperativo, com pontos de preempção em back-edges de loops (`PSP_LOOP`) para evitar que telas de carregamento travem a thread de áudio.
3. **GE assíncrono (`psp_ge_set_async(1)`):** listas gráficas rodam em paralelo à CPU, como no PSP real.
4. **Áudio sincronizado (9 canais em 1 dispositivo SDL2):** `sceAudio` (ch 0–7) + `sceVaudio` (ch 8) compartilham um único dispositivo SDL2 (44.1 kHz, S16 stereo) com *ring buffers* individuais, alvo comum de *prefill* e grade de tempo de 100 ms de tolerância — mantendo *keysounds* e BGM em sincronia.
5. **Relógio nativo 59.94 Hz:** sincronizado com relógio monotônico do host, desacoplado da taxa do monitor.
6. **Instrumentação de Bring-Up pronta:** tracing de HLE, census de comandos GE, watchpoints de leitura/escrita em memória, watchdog de loops infinitos, `POKE`/`POLL`, dumps de RAM/VRAM e clock virtual determinístico.

### 2.3 Pipeline Completo (ISO -> Binário Nativo)

```text
ISO / CSO / CHD
  │
  ├─(1) Extração ISO9660 ────► <data>/disc/PSP_GAME/... (lê PARAM.SFO e extrai arquivos)
  │
  ├─(2) pspdecrypt (GPL-3.0) ► <data>/module/eboot.raw.elf (processo externo separado)
  │
  ├─(3) es_prxreloc (se PRX) ► <data>/module/eboot.elf (aplica relocações segment-relative)
  │
  ├─(4) allegrexrecomp emit ─► build/gen/popn_*.c (MIPS -> C11 + popn_register.c)
  │       └─ check_delay_slots.py (valida integridade de delay slots)
  │
  └─(5) Compilação + Link ───► Executável nativo (Windows .exe) ou libpopn_game.so (Android)
          ├── gen/popn_*.c              (código do jogo traduzido)
          ├── game/host.c               (loop principal, init, args, SDL2/Vulkan)
          ├── game/hle_popn.c           (HLEs adicionais: sceUmdUser, sceUtility, sceAtrac, sceMpeg...)
          ├── game/guest_patches.c      (interceptações opcionais via -Wl,--wrap=psp_func_<ADDR>)
          ├── libpsprecomp.a            (runtime CPU/MEM/HLE/GE/Vulkan/SDL2)
          └── SDL2 + FFmpeg (libavcodec, libavutil) + Vulkan
```

### 2.4 Arquivos-Chave de Referência no `emotionalsense-p3`
- [CMakeLists.txt](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/CMakeLists.txt) e [game/CMakeLists.txt](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/game/CMakeLists.txt): organização do build CMake e `--wrap`.
- [game/host.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/game/host.c): sequência exata de boot (`psp_mem_init` -> `psp_module_load` -> `psp_cpu_reset` -> `psp_hle_init` -> HLEs do jogo -> `psp_io_set_root` -> `psp_recomp_register` -> `psp_window_start` -> `psp_render_current()->init` -> `psp_module_start` -> loop `psp_threadman_yield`).
- [game/hle_djmax.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/game/hle_djmax.c): implementações HLE extras altamente reaproveitáveis (`sceUmdUser`, `Kernel_Library` memcpy/memset, `sceDisplayGetFramePerSec`, `sceRtc`, `sceUtility` savedata/msgdialog, `sceVaudio`, `sceAtrac3plus`, `sceMpeg` com `at3_dec.c` e `avc_dec.c` usando FFmpeg).
- [tools/es_prxreloc.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/tools/es_prxreloc.c): relocador estático PRX em C11 puro (sem dependências).
- [launcher/es_pipeline.py](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/launcher/es_pipeline.py): leitor ISO9660 em Python + orquestração do pipeline de desenvolvimento.
- [docs/technical.md](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/docs/technical.md) e [psprecomp/docs/BRINGUP.md](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/psprecomp/docs/BRINGUP.md): metodologia científica de depuração e bring-up.

---

## 3. Como Funcionam os Dois Alvos (Windows x64 e Android arm64)

### 3.1 Windows x64
- **Toolchain recomendada:** **`llvm-mingw` (UCRT, x86_64)** — Clang + LLD + UCRT.
  - *Por quê?* O `emotionalsense-p3` usa exatamente `llvm-mingw` no Windows x64 ([.github/workflows/release.yml](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/.github/workflows/release.yml)). Ele suporta nativamente `-Wl,--wrap=psp_func_XXXXXXXX` (usado para *guest patches*, que o MSVC não suporta da mesma forma) e gera código C11/GNU11 compatível com o `psprecomp`.
- **Bibliotecas necessárias:**
  - `SDL2` (janela, input de teclado/gamepad, áudio).
  - `FFmpeg` (LGPL shared: `libavcodec` + `libavutil`, caso o jogo use ATRAC3/ATRAC3+ ou H.264/PSMF).
  - `Vulkan` (import lib `libvulkan-1.a` gerada de `vulkan-1.def` contra a `vulkan-1.dll` do sistema).
  - `pspdecrypt.exe` (compilado separadamente com OpenSSL `libcrypto` + `zlib` estáticos).
- **Distribuição futura (opcional):** Launcher portátil (Python + PyInstaller) carregando um *kit* (compilador `llvm-mingw` + headers + `allegrexrecomp.exe` + `pspdecrypt.exe` + DLLs) para compilar localmente na máquina do usuário final.

### 3.2 Android (arm64-v8a, API 26+)
No Android moderno (Android 10+ / API 29+), há duas grandes restrições:
1. **W^X / SELinux:** um app **não pode** executar binários nem carregar `dlopen`/`System.load()` de um `.so` gravado na pasta gravável `filesDir`.
2. **Alinhamento de página de 16 KB (Android 15+):** todo `.so` precisa ser linkado com `-Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384`.

**Como o `emotionalsense-p3` resolve isso com elegância** (ver [scripts/android_build_deps.sh](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/scripts/android_build_deps.sh), [RecompPipeline.kt](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/android/app/src/main/java/io/emotionalsense/p3/RecompPipeline.kt) e [GameModulePackager.kt](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3/android/app/src/main/java/io/emotionalsense/p3/GameModulePackager.kt)):
- **Fase 1 (Desenvolvimento rápido):** Cross-compilar `libpopn_game.so` diretamente no PC usando o **Android NDK (r27 / 27.2.12479018)** e empacotá-lo em um APK de debug local para testar no celular/emulador via `adb` (muito mais rápido para iterar!).
- **Fase 2 (Distribuição BYOD no celular):**
  - O APK launcher inclui em `jniLibs/arm64-v8a/` (diretório executável pelo Android) as ferramentas compiladas como PIE/ET_DYN com nome `lib*.so`: `libpspdecrypt.so`, `liballegrexrecomp.so`, `libes_prxreloc.so`, `libclang21.so` + `liblld.so` (extraídos dos pacotes Termux `aarch64`), `libSDL2.so`, `libavcodec.so`, `libavutil.so`.
  - Em `assets/kit-arm64-v8a.tgz`: `libpsprecomp.a`, objetos `.o` pré-compilados de `game/`, sysroot mínimo do NDK e headers.
  - No celular, o app extrai a ISO, gera os `.c`, compila `libpopn_game.so` usando `libclang21.so` + `liblld.so`, empacota e assina um **mini-APK auxiliar** contendo apenas a `.so` compilada (`GameModulePackager`), solicita a instalação desse módulo ao Android e o `GameActivity` (`SDLActivity`) carrega a `.so` instalada + overlay de controles touch.

---

## 4. Pontos Específicos para Investigar em Pop'n Music Portable 1 & 2

Assim que as ISOs forem adicionadas ao projeto (em uma pasta local ignorada pelo git, ex: `isos/`), estas são as primeiras perguntas técnicas que vamos responder por inspeção direta:

1. **Layout da ISO (`PSP_GAME/`):**
   - Quais arquivos existem em `SYSDIR/` e `USRDIR/`?
   - Há módulos `.prx` próprios do jogo (ex: codecs, loaders, overlay PRXs) além de `EBOOT.BIN`? *(Nota: `psprecomp` foca no executável principal; se o jogo carregar PRXs customizados em runtime, precisaremos saber logo no início!)*
2. **Estrutura do `EBOOT.BIN` descriptografado:**
   - É ELF estático (`ET_EXEC`) ou PRX relocável (`ET_PRX` / `0xFFA0`)?
   - Os nomes das seções estão presentes ou zerados? Quantos segmentos `PT_LOAD` existem?
   - Qual a taxa de cobertura do `allegrexrecomp funcs` sobre a seção `.text`?
   - Existem construtores C++ fora de `.text` ou jump tables incomuns?
3. **Tabela de Imports do Firmware (NIDs / módulos `sce*`):**
   - Listar **todos** os módulos e funções do firmware que Pop'n Music Portable 1 importa (comparar com o que `burnermanx/psprecomp` + `hle_djmax.c` já implementam!).
   - Verificar quais codecs de áudio/vídeo usa: `sceSasCore` (VAG/ADPCM)? `sceAtrac3plus`? `sceAudio`? `sceVaudio`? `sceMpeg` (PSMF/H.264)? `sceMp3`?
   - Verificar diálogos/utilitários: `sceUtilitySavedata`, `sceUtilityMsgDialog`, `sceUtilityOsk`, `sceFont` / `libfont`?
   - Verificar se existe verificação anti-cópia via `umd0:` ou `sceUmdUser`.
4. **Renderização (GE):**
   - Rodar censo de comandos GE (`PSPRECOMP_GE_CENSUS=1`) para descobrir se o jogo usa comandos que o `psprecomp` atualmente ignora (ex: *block transfer* `TRXKICK`, *stencil*, *mipmaps*, *texture matrix*, *morphing* 3D para personagens/efeitos).
5. **Controles & UX específicos de Pop'n Music:**
   - Pop'n Music Portable possui modos **5 botões**, **7 botões** e **9 botões** (no PSP: 9 botões usam D-pad + botões de face + L/R).
   - Tanto no **Windows** (teclado 9 teclas estilo BMS/Pop'n + controle) quanto no **Android** (overlay touch customizado de 5/7/9 botões grandes estilo arcade/Pop'n!), teremos uma vantagem enorme em jogabilidade sobre o PSP original.

---

## 5. Ambiente Isolado / Portátil (Zero Alterações no Windows)

**Decisão do projeto:** 100% das ferramentas, SDKs, caches e compiladores ficarão **confinados dentro desta pasta** (sem `winget`, sem alterar `PATH` do sistema, sem Registro do Windows, sem `Program Files` e sem sujar `%APPDATA%`/`%USERPROFILE%`). Se um dia esta pasta for apagada, não sobra nada no Windows.

### O que já existe no Windows (somente leitura / reutilizado)
- `git` — `2.56.0.windows.2`
- `Python` — `3.14.7` (usado apenas para criar a `.venv/` local)

### Estrutura do ambiente portátil dentro do projeto

```text
Pop'n Music Recomp/
├── .venv/                  # Ambiente virtual Python (pip, cmake, ninja, pillow, etc.)
├── tools/
│   ├── llvm-mingw/         # Clang + LLD + UCRT x86_64 portátil (.zip oficial)
│   ├── sdl2/               # SDL2-devel MinGW x86_64 portátil (.tar.gz oficial)
│   ├── ffmpeg/             # FFmpeg LGPL win64 shared portátil (.zip oficial)
│   ├── vulkan/             # libvulkan-1.a gerada localmente via llvm-dlltool
│   ├── pspdecrypt/         # pspdecrypt.exe compilado localmente com llvm-mingw
│   ├── jdk/                # (Fase Android) Temurin JDK 21 portátil (.zip)
│   ├── android-sdk/        # (Fase Android) cmdline-tools + NDK 27.2.12479018
│   └── gradle-home/        # (Fase Android) GRADLE_USER_HOME + ANDROID_USER_HOME locais
├── enter-env.ps1           # Ativa o ambiente APENAS na sessão atual do terminal
├── isos/                   # Suas ISOs locais (ignorado pelo git)
└── ...
```

### Checklist da Fase 0 (Ambiente Windows x64 portátil)
- [x] Criar `.venv/` local e instalar `cmake` (`4.5.1`) e `ninja` (`1.13.2`) dentro dela (cache isolado em `tools/pip-cache`).
- [x] Baixar e extrair `llvm-mingw` (`20261104`, Clang `23.1.5` UCRT x86_64) em `tools/llvm-mingw/` (SHA-256 verificado).
- [x] Baixar e extrair `SDL2` (`2.30.9` MinGW x86_64) em `tools/sdl2/` e `FFmpeg` (`n8.1.3` LGPL win64) em `tools/ffmpeg/` (SHA-256 verificado).
- [x] Gerar `tools/vulkan/libvulkan-1.a` (86 símbolos) via `llvm-dlltool` (zero instalação do Vulkan SDK).
- [x] Preparar `tools/bin/pspdecrypt.exe` (estático, `1,726,976` bytes, compilado com `llvm-mingw` + `zlib`/`openssl` portáteis extraídos de `.pkg.tar.zst` + patch `pboot-seed`).
- [x] Criar `enter-env.ps1` e `enter-env.bat` para ativar o ambiente isolado sob demanda.
- [x] Compilar `tools/bin/allegrexrecomp.exe`, `tools/bin/es_prxreloc.exe` e `libpsprecomp.a` com testes unitários.

### Necessário apenas na Fase 4 (Android — também 100% portátil)
- [ ] Extrair Temurin JDK 21 (`.zip`) em `tools/jdk/`.
- [ ] Extrair Android Command-line Tools (`.zip`) em `tools/android-sdk/` com `ANDROID_HOME`, `ANDROID_USER_HOME` e `GRADLE_USER_HOME` apontando para dentro de `tools/`.
- [ ] Instalar `platforms;android-36`, `build-tools;36.0.0` e `ndk;27.2.12479018` dentro de `tools/android-sdk/`.

---

## 6. Plano de Execução — MVP Windows x64 (`Pop'n Music Portable 2`)

### Protocolo de Trabalho (Obrigatório)
- **Um passo isolado por vez:** nunca avançar automaticamente para o passo seguinte antes da revisão.
- **Testes obrigatórios em cada passo:** cada passo só é concluído após rodar verificações concretas.
- **Fechamento padronizado no fim de cada passo** (registrado na Seção 7 deste guia e reportado no chat):
  1. **O que foi feito**
  2. **Testes executados e sucessos**
  3. **O que precisou ser redefinido / ajustado**
  4. **Prontidão para o próximo passo (Go / No-Go)**

---

### Passo 1 — Ambiente 100% Isolado nesta Pasta (`.venv/` + `tools/`)
- **Escopo:**
  - Criar `.venv/` local e instalar `cmake` e `ninja` dentro dela.
  - Baixar versões portáteis em `tools/`: `llvm-mingw` (Clang/LLD x64 UCRT), `SDL2` (MinGW x64), `FFmpeg` (LGPL win64 shared).
  - Gerar `tools/vulkan/libvulkan-1.a` localmente via `llvm-dlltool`.
  - Criar `enter-env.ps1` (ativa `PATH` apenas na sessão atual, sem tocar no Windows global).
  - Compilar as 3 ferramentas base locais: `allegrexrecomp.exe`, `es_prxreloc.exe` e `pspdecrypt.exe`.
- **Testes de aceite:**
  - Confirmar que `cmake`, `ninja`, `clang`, `lld`, `allegrexrecomp.exe`, `es_prxreloc.exe` e `pspdecrypt.exe` executam a partir de `.venv/` e `tools/` com `--version` / `--help`.
  - Rodar testes unitários do `psprecomp` (`ctest`: decoder, emitter, rasterizer, keymap) e `test_prxreloc.py`.
  - Confirmar que nenhuma variável global do Windows foi modificada.

### Passo 2 — Extração, Descriptografia e Raio-X do `EBOOT.BIN` (`ULJM05959`)
- **Escopo:**
  - Extrair `isos/Pop'n Music Portable 2 (Japan).iso` para `work/data/disc/`.
  - Descriptografar `PSP_GAME/SYSDIR/EBOOT.BIN` -> `work/data/module/eboot.raw.elf` com `pspdecrypt.exe`.
  - Verificar se é PRX relocável e aplicar `es_prxreloc.exe` -> `work/data/module/eboot.elf`.
  - Executar `allegrexrecomp` (`info`, `funcs`, `emit`) gerando o corpus C em `work/gen/` e mapeando **100% dos imports de firmware (`sce*`)** chamados pelo jogo.
- **Testes de aceite:**
  - Verificar integridade dos 331 arquivos extraídos (tamanho == ISO9660).
  - Confirmar cabeçalho `\x7fELF` válido após descriptografia e relocação (zero erros no `es_prxreloc`).
  - Validar cobertura de funções/seções no `allegrexrecomp` e rodar `check_delay_slots.py` com **0 erros**.
  - Produzir tabela completa de imports `sce*` (já suportados no `psprecomp` vs faltantes).

### Passo 3 — Projeto Mínimo + Teclado Configurável + Primeiro Executável (`popn2-game.exe`)
- **Escopo:**
  - Criar a estrutura limpa do projeto `popn2` (`CMakeLists.txt`, `game/host.c` enxuto, `game/hle_popn2.c` com base de HLEs e `keymap.txt` configurável para todos os botões do PSP).
  - Sem melhorias gráficas/mods (1x nativo 480×272 na janela, fiel ao original).
  - Compilar e linkar `build/game/popn2-game.exe` junto com as DLLs (`SDL2.dll`, FFmpeg DLLs) na pasta de build.
- **Testes de aceite:**
  - Compilação e linkagem limpas (código 0, sem símbolos indefinidos).
  - Teste unitário/CLI de carregamento do `keymap.txt` (confirmar que teclas customizadas são aceitas e rejeitam entradas inválidas).
  - Smoke test de execução inicial (`--help` / boot controlado com watchdog de timeout) confirmando que `eboot.elf` carrega, registra funções e inicia `module_start`.

### Passo 4 — Bring-Up Iterativo (Boot → Menus → Gameplay + Áudio + Saves)
- **Escopo:**
  - Subpasso 4a (Boot & Logs): resolver imports HLE faltantes, acessos inválidos ou travamentos no startup até o jogo inicializar `sceDisplay`/`sceGe`.
  - Subpasso 4b (Vídeo & Menus): alcançar tela de título e menus principais renderizando corretamente (Software / Vulkan).
  - Subpasso 4c (Input & Saves): validar navegação pelos menus via `keymap.txt` e leitura/escrita de save em `work/data/ms/PSP/SAVEDATA/`.
  - Subpasso 4d (Áudio & Gameplay): integrar `sceAtrac3plus` / `sceAudio` / `sceSasCore` até entrar em uma música jogável com notas e áudio funcionando.
- **Testes de aceite:**
  - Captura de frames (`--capture` / PPM) confirmando telas renderizadas (título, seleção de música, gameplay).
  - Logs sem `dispatch miss` críticos, sem travamento no watchdog e com taxa de vblank estável (~59.94 Hz).
  - Teste de persistência de save e relatório de canais de áudio ativos (`psprecomp_audio_report`).

### Passo 5 — Validação Final do MVP Windows x64
- **Escopo:**
  - Revisão final da configuração de teclado (`keymap.txt`) pensada para navegação nos menus e modos 5/7/9 botões.
  - Teste interativo pelo usuário no Windows x64 real (navegação + gameplay completo de uma música).
- **Testes de aceite:**
  - Aprovação prática do usuário jogando no Windows x64.

---

### Fases Futuras (Somente após aprovação do MVP acima)
- **Fase Futura A:** Melhorias opcionais no Windows x64 (resolução interna, v1.02, DLC, launcher portátil).
- **Fase Futura B:** Port **Android (`arm64-v8a`)** do Pop'n Music Portable 2 (NDK + controles touch 5/7/9 botões).
- **Fase Futura C:** **Pop'n Music Portable 1 (`ULJM05605`)** seguindo o mesmo processo validado.

---

## 7. Relatórios de Fechamento por Passo

### Passo 4 — Bring-Up Iterativo (Boot → Menus → Gameplay + Áudio + Saves) — **CONCLUÍDO (GO)**
**Data:** 2026-12-12

1. **O que foi feito:**
   - **Auto-descoberta de caminhos + log de erro em [game/host.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/host.c):**
     - Implementados `resolve_data_dir()` e `resolve_keymap_path()` buscando relativamente ao diretório de trabalho E ao diretório do executável (`GetModuleFileNameA`: `../../work/data`, `../../keymap.txt`), resolvendo o fechamento imediato ao dar duplo clique em `build/game/popn2-game.exe`.
     - Definido `vulkan` como renderizador padrão (com fallback automático para `software`) e adicionado `log_fatal()` gravando `popn2_error.log` ao lado do `.exe` em caso de falha crítica de inicialização.
   - **Correção de 3 bugs reais descobertos no runtime `psprecomp` (documentados abaixo caso `refs/psprecomp` seja reclonado):**
     - **[refs/psprecomp/src/vfpu.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/psprecomp/src/vfpu.c#L649) (`psp_vtfm`):** a multiplicação matriz×vetor fazia `m[c][r] * in[c]` em vez de `m[r][c] * in[c]` (semântica `vs^T * vt` da VFPU do PSP, usada por `vtfm4` no jogo para posicionar todos os sprites via Scratchpad RAM `0x00010000`). A correção fez KONAMI, BEMANI, Tela Título, Menus e Gameplay renderizarem com alinhamento perfeito.
     - **[refs/psprecomp/src/hle/threadman.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/psprecomp/src/hle/threadman.c#L1057-L1080) (`psp_threadman_frame_wait`):** alterado `g_frame_index` para índice por thread (`HOST_TLS g_tls_frame_index`) sobre a grade global de 60 Hz. Antes, a thread de áudio ATRAC (`0x16294`, 21,5 Hz) também chamava `sceDisplayWaitVblankStartCB` e roubava ~22 vblanks/s da thread principal, derrubando o jogo de 60 FPS para ~38 FPS assim que a música começava!
     - **[refs/psprecomp/src/hle/display.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/psprecomp/src/hle/display.c#L461-L476) (`hle_WaitVblank`):** protegido `g_vblank_count` para não contar em dobro quando duas threads acordam no mesmo VBlank (`now_us >= g_last_vb_us + 8000`).
   - **Correções HLE em [game/hle_popn2.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/hle_popn2.c):**
     - **`sceRtc` (`fill_psp_time`):** substituído `time(NULL)` + `us=0` por relógio ancorado + `psp_clock_us()`, garantindo precisão de 1 microssegundo contínua em `sceRtcGetCurrentClock` e `sceRtcGetTick` (que o jogo chama todo frame para sincronismo de BGM/ritmo!).
     - **`sceUtilitySavedata` (`hle_SavedataInitStart`):** corrigido sufixo wildcard `"<>"` (`ULJM05959` em vez de `ULJM05959%3C%3E`) e adicionados os modos exatos usados pelo jogo: `mode=12` (`MAKEDATASECURE` para gravar `POP2DAT`), `mode=15` (`READDATASECURE` retornando `0x80110327` `RW_NO_DATA` quando ausente), `mode=7`/`21` (`SIZES`/`GETSIZE`), além dos modos padrão `0..6`.

2. **Testes executados e sucessos:**
   - **Renderização visual completa (Vulkan em NVIDIA GTX 1660 SUPER, 1x nativo 480×272):**
     - Validados por captura de frame todos os estágios do jogo sem artefatos: Aviso japonês → **KONAMI** → **BEMANI** → **Tela Título ("PRESS START BUTTON")** → **MODE SELECT** (`PARTY`, `FREEPLAY`, `OPTION`) → **BUTTON SELECT** (`5/7/9 BUTTON`) → **CHARACTER SELECT** (`Mimi`) → **MUSIC SELECT** (`POPS - I REALLY WANT TO HURT YOU`, banners e fontes japonesas nítidas) → **NORMA SELECT** → **PLAY OPTION** → **LOADING...** → **GAMEPLAY ATIVO 5 BOTÕES** (notas caindo, personagens Mimi & RIE♥chan animados, HUD, Score/Combo/Groove Gauge/BPM 142) e também **PARTY MODE** (sala + diálogos japoneses) e **GAME OPTION** (`KEY CONFIG`, `SAVE&LOAD`).
     - **`bad_mem=0`** e **`unimpl_hle=0`** em todas as execuções (mais de 10 milhões de comandos GE processados).
   - **Estabilidade de 60 FPS em tempo real (`EMOTIONALSENSE_TRACE_FPS=1`):**
     - Confirmado **60.00 FPS cravados** (`vblanks=60`, `flips=60/s`) mesmo com BGM ATRAC3+ e SFX SAS tocando simultaneamente.
   - **Áudio real (`psprecomp_audio_report` em tempo real):**
     - Canal 1 (ATRAC3+ BGM, `2048` samples/bloco): `738` blocos, **`play=0` underruns, `dropped=0`**.
     - Canal 2 (SAS SFX, `256` samples/bloco): `10,734` blocos, **`play=0` underruns, `dropped=0`**.
     - Nível real confirmado: `mean_dBFS=-40.1`, `max_dBFS=-14.6` (áudio ativo, sem mudo e sem drop).
   - **Persistência de Savedata (`POP2DAT`):**
     - Navegado até `GAME OPTION → SAVE&LOAD → SAVE`: gravou `343,864` bytes em `work/data/ms/PSP/SAVEDATA/ULJM05959/POP2DAT`.
     - Reiniciado o jogo: `SavedataInitStart mode=15` leu os `343,864` bytes de volta com sucesso (`RELOAD_EXIT=0`).
   - **Fontes (`sceLibFont`):** confirmadas `0` chamadas em todo o fluxo; o jogo usa fontes bitmap próprias (kanji/kana/ASCII renderizados com nitidez total).
   - **Execução direta & fallback:**
     - Execução direta de `.\popn2-game.exe` a partir de `build\game\` sem flags de caminho: `RC=0`, Vulkan ativo, `keymap.txt` carregado (`refused=0`).
     - Fallback `--renderer software`: `RC=0`, `128,754/130,560` pixels renderizados.
     - Validação `--test-keymap keymap.txt`: `RC=0`, `refused=0`.

3. **O que precisou ser redefinido / ajustado:**
   - **Duplo clique em `build\game\popn2-game.exe`:** ajustado para localizar `work/data` e `keymap.txt` automaticamente via diretório do executável e gravar `popn2_error.log` em falhas fatais.
   - **Bug de VFPU (`psp_vtfm`):** diagnosticado via `POPN2_WATCH_W` que todos os sprites colapsavam em `(0,0)` por causa de transposição invertida em `refs/psprecomp/src/vfpu.c:649`.
   - **Queda de 60 → 38 FPS durante BGM:** diagnosticado via `EMOTIONALSENSE_TRACE_FPS=1` que a thread ATRAC chamava `sceDisplayWaitVblankStartCB` e competia pelo mesmo `g_frame_index` global; corrigido em `threadman.c` e `display.c`.
   - **Precisão de `sceRtc` e modos de `sceUtilitySavedata`:** ajustados após inspeção direta do código recompilado (`popn2_funcs_012.c`), destravando clock em microssegundos e gravação/leitura real de `POP2DAT` (`mode=12` e `mode=15`).
   - **Atenção para manutenção:** há 3 patches locais em `refs/psprecomp/` (`src/vfpu.c`, `src/hle/threadman.c`, `src/hle/display.c`); se `refs/psprecomp` for reclonado no futuro, reaplicar esses 3 ajustes (ou salvá-los como `.patch` em `scripts/`).

4. **Prontidão para o Passo 5:** **GO** — o jogo já roda nativamente em Windows x64 a 60 FPS reais (Vulkan), com gráficos fiéis 1x, áudio ATRAC3+ e SAS funcionando, saves persistindo e teclado configurável. Pronto para o teste interativo do usuário e ajustes finais de `keymap.txt` no Passo 5!

---

### Passo 3 — Projeto Mínimo + Teclado Configurável + Primeiro Executável (`popn2-game.exe`) — **CONCLUÍDO (GO)**
**Data:** 2026-12-11

1. **O que foi feito:**
   - Criada a estrutura limpa do projeto nativo Windows x64 (1x fiel ao original, sem mods/upscale):
     - [CMakeLists.txt](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/CMakeLists.txt) e [game/CMakeLists.txt](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/CMakeLists.txt)
     - [game/host.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/host.c) (boot, janela SDL2, carregamento de `keymap.txt` pós-`SDL_Init`, `--test-keymap`, `--frames`, `--capture`, `--timeout` watchdog)
     - [game/hle_popn2.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/hle_popn2.c) (implementação HLE completa dos módulos mapeados no Passo 2: `LwMutex`, `FPL`, `sceUmdUser`, `sceDisplay`, `sceRtc`, `sceUtility` Savedata/MsgDialog/Install/OSK/Netconf, `sceAtrac3plus`, `sceLibFont` stub, `scePspNpDrm` stub, `sceNet*`/`sceWlan` stubs)
     - [game/at3_dec.h](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/at3_dec.h) e [game/at3_dec.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/at3_dec.c) (decodificador ATRAC3/ATRAC3+ via FFmpeg `libavcodec`)
     - [keymap.txt](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/keymap.txt) (configuração editável de todas as teclas do PSP)
     - [scripts/build_popn2.py](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/scripts/build_popn2.py) (build portátil de 1 comando)
   - Compilado e linkado `build/game/popn2-game.exe` (`20.77 MB`, 164 unidades em 36 s, 0 erros) com DLLs portáteis (`SDL2.dll`, `avcodec-62.dll`, `avutil-60.dll`, `swresample-6.dll`, `libwinpthread-1.dll`) e `keymap.txt` copiados ao lado do executável.

2. **Testes executados e sucessos:**
   - **Build & linkagem:** 164/164 unidades compiladas e linkadas com código `0`, zero símbolos indefinidos.
   - **CLI `--help`:** executado com código `0`.
   - **Validação de teclado (`--test-keymap`):**
     - `keymap.txt` padrão: `refused=0`, `RC=0` (todas as 12 teclas aplicadas corretamente no Windows SDL2 pós-`SDL_Init`).
     - Keymap customizado (estilo 9 botões): `refused=0`, `RC=0` (remapeamento completo confirmado).
     - Keymap inválido/reservado (`Escape`, ação inexistente, tecla inexistente): `refused=3`, `RC=1` (rejeição correta).
   - **Smoke test de boot (`--frames 120 --timeout 10 --renderer software --capture work/smoke_frame.ppm`):**
     - **O jogo já deu boot e renderizou a tela inicial na primeira execução!**
     - `module_start` retornou `0x00000000` (`106` construtores C++ executados).
     - Alcançou **120 vblanks** sem travar (`SMOKE_RC=0`).
     - **`bad_mem=0`** (zero acessos inválidos à memória) e **`unimpl_hle=0`** (zero chamadas HLE faltantes no boot!).
     - **GE:** `121` display lists, `13,375` comandos, `2,746` vértices, `46,003,008` pixels escritos.
     - **Áudio:** `__sceSasCore` x642 + `sceAudioOutputPannedBlocking` x642 já rodando na thread de som.
     - **Frame capturado (`work/smoke_frame.ppm`):** `127,583 / 130,560` pixels não-pretos — tela japonesa inicial de aviso renderizada de forma nítida e correta!

3. **O que precisou ser redefinido / ajustado:**
   - Na primeira tentativa de execução, `popn2-game.exe` retornou `0xC0000135` (`STATUS_DLL_NOT_FOUND`). Verificamos com `llvm-objdump -p` que faltava copiar `libwinpthread-1.dll` (de `tools/llvm-mingw/x86_64-w64-mingw32/bin/`). A cópia automática foi adicionada ao `POST_BUILD` em [game/CMakeLists.txt](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/CMakeLists.txt), resolvendo definitivamente.
   - A descoberta do Passo 1 sobre SDL2 no Windows se confirmou: inicializar o subsistema de vídeo antes de aplicar o `keymap.txt` fez o remapeamento de teclas funcionar 100% (`refused=0`).

4. **Prontidão para o Passo 4:** **GO** — o executável já boota, renderiza vídeo, roda a thread de áudio e carrega o `keymap.txt` sem nenhum erro de memória ou HLE. Prontos para avançar pelo boot até tela título, menus, saves, áudio `.at3` e gameplay no Passo 4!

---

### Passo 2 — Extração, Descriptografia e Raio-X do `EBOOT.BIN` (`ULJM05959`) — **CONCLUÍDO (GO)**
**Data:** 2026-12-11

1. **O que foi feito:**
   - Criados scripts reutilizáveis: [scripts/prepare_popn2.py](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/scripts/prepare_popn2.py) e [scripts/audit_imports.py](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/scripts/audit_imports.py).
   - Extraída toda a ISO `isos/Pop'n Music Portable 2 (Japan).iso` para `work/data/disc/` (`331` arquivos, `1,392.0 MiB`), gerado `work/data/disc_lba.txt` e criada pasta de saves `work/data/ms/`.
   - Descriptografado `PSP_GAME/SYSDIR/EBOOT.BIN` via `pspdecrypt.exe` (`tag D91613F0`, type 2) gerando `work/data/module/eboot.raw.elf` (`1,282,005` bytes, `sha256=6df4c5f0b126f9fa...`, `ET_PRX`, `entry=0x000B3098`, 2 segmentos `PT_LOAD` + tabela de relocação `0x700000A0`, 58 seções).
   - Aplicadas as relocações estáticas com `es_prxreloc.exe` -> `work/data/module/eboot.elf` (sem erros).
   - Executado `allegrexrecomp` (`info`, `funcs`, `emit`), gerando **130 arquivos `.c` + 1 `.h`** em `work/gen/` (`popn2_funcs_000..127.c`, `popn2_imports.c`, `popn2_register.c`, `popn2_funcs.h`).
   - Auditados **100% dos 182 imports distintos** de firmware (`sce*`), cruzando contra `refs/psprecomp/src/hle/` e `refs/emotionalsense-p3/game/hle_djmax.c`, com resolução exata via SHA-1 de todos os 27 NIDs faltantes fora da pilha de rede Ad-Hoc.

2. **Testes executados e sucessos:**
   - **Integridade da extração:** `331/331` arquivos verificados byte-a-byte em tamanho contra a tabela ISO9660.
   - **Descriptografia + Relocação PRX:** cabeçalho `\x7fELF` válido; `pspdecrypt.exe` e `es_prxreloc.exe` concluíram com código `0`.
   - **Cobertura do recompilador (`allegrexrecomp`):**
     - **92,2% de `.text` alcançado** (`8,189` funções, `23,762` entradas internas, `105` jump tables resolvidas -> `1,395` alvos, **0 saltos computados não resolvidos**).
     - Apenas `0,11%` de instruções VFPU (`247` de `215,822`) e `0,04%` inválidas (`76`).
   - **Validação de delay slots (`check_delay_slots.py work/gen`):** **0 erros** (código `0`).
   - **Cobertura pré-existente de HLE (182 NIDs distintos):**
     - **94 (51,6%)** já existem prontos no `psprecomp` (`sceSasCore` 21/21, `sceAudio` 6/6, `sceGe_user` 9/9, `sceCtrl` 2/2, `ModuleMgrForUser` 5/5, `StdioForUser` 3/3, `scePower` 1/1, `sceSuspendForUser` 1/1).
     - **33 (18,1%)** já têm referência pronta no `hle_djmax.c` (`sceAtrac3plus` 13/13, `sceUmdUser` 2/2, `SysMemUserForUser` 6/6, `sceUtility` 14/23, `Kernel_Library` 2/6, `sceRtc` 1/2).
     - **32 (17,6%)** são apenas pilha de rede Ad-Hoc/Wi-Fi (`sceNet*`, `sceWlanGetEtherAddr`, `sceUtilityNetconf*`) — podem ser stubados no MVP single-player.
     - **Apenas 23 NIDs não-rede realmente novos** a implementar/stubar:
       - `ThreadManForUser` / `Kernel_Library` (8): **LwMutex** (`Create/Delete/Lock/Unlock`) + **FPL** (`Create/Delete/Allocate/Free`).
       - `sceDisplay` (2): `sceDisplayWaitVblankStart`, `sceDisplayGetVcount`.
       - `sceUtility` (5): `sceUtilityOsk` (`InitStart/Update/ShutdownStart/GetStatus`) + `sceUtilityMsgDialogAbort`.
       - `sceLibFont` (2): `sceFontGetCharInfo`, `sceFontGetCharGlyphImage_Clip`.
       - `scePspNpDrm_user` (2): `sceNpDrmSetLicenseeKey`, `sceNpDrmEdataSetupKey`.
       - Avulsos (4): `sceIoIoctlAsync`, `sceKernelDcacheWritebackRange`, `sceRtcGetTick`, `sceKernelLoadExec`.
     - **Zero** imports de `sceMpeg` ou `sceVaudio` (confirmando que o jogo não usa vídeo PSMF/H.264!).

3. **O que precisou ser redefinido / ajustado:**
   - O parser inicial de `audit_imports.py` foi ajustado para o formato exato dos comentários emitidos em `popn2_imports.c` (`/* Lib :: NID 0x... */`) e enriquecido com tabela SHA-1 para nomear 100% dos NIDs faltantes.
   - Observação técnica: o `EBOOT.BIN` declara `207` entradas na tabela de imports, das quais `182` são chamadas distintas efetivamente referenciadas nas `8,189` funções emitidas. Se alguma função adicional for alcançada em runtime, o `psprecomp` loga o NID automaticamente.

4. **Prontidão para o Passo 3:** **GO** — corpus C validado com 0 erros de delay slot e mapa completo de firmware em mãos; prontos para montar o projeto mínimo `popn2-game.exe` com teclado configurável.

---

### Passo 1 — Ambiente 100% Isolado nesta Pasta (`.venv/` + `tools/`) — **CONCLUÍDO (GO)**
**Data:** 2026-12-11

1. **O que foi feito:**
   - Criado ambiente virtual Python local `.venv/` com `cmake 4.5.1` e `ninja 1.13.2` (cache em `tools/pip-cache/`).
   - Criados scripts reproduzíveis: [scripts/setup_env.py](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/scripts/setup_env.py), [scripts/gen_vulkan_lib.py](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/scripts/gen_vulkan_lib.py) e [scripts/build_pspdecrypt.py](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/scripts/build_pspdecrypt.py).
   - Baixados (com SHA-256 verificado) e extraídos em `tools/`: `llvm-mingw` (`20261104` / Clang `23.1.5` UCRT x64), `SDL2 2.30.9` MinGW x64, `FFmpeg 8.1` LGPL win64 shared e código-fonte do `pspdecrypt` (`c156627`).
   - Gerada `tools/vulkan/libvulkan-1.a` (86 símbolos) sem instalar Vulkan SDK.
   - Compilados na pasta `tools/bin/`: `allegrexrecomp.exe`, `es_prxreloc.exe` e `pspdecrypt.exe` (estático, `1.73 MB`, com `pspdecrypt-pboot-seed.patch`), além de `libpsprecomp.a` e 26 executáveis de teste em `tools/build-psprecomp/`.
   - Criados [enter-env.ps1](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/enter-env.ps1) e [enter-env.bat](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/enter-env.bat).

2. **Testes executados e sucessos:**
   - **Execução das ferramentas:** `cmake 4.5.1`, `ninja 1.13.2`, `clang 23.1.5`, `allegrexrecomp.exe`, `es_prxreloc.exe` e `pspdecrypt.exe` rodam normalmente direto de `.venv/` e `tools/`.
   - **Isolamento do Windows:** verificado via `Get-Command` — **zero** ferramentas instaladas no PATH global do Windows (`ISOLATION_OK`).
   - **Testes `es_prxreloc`:** `test_prxreloc.py` passou 100% (*synthetic equivalence tests passed*).
   - **Testes `psprecomp` (`ctest`):** 22/33 passaram imediatamente — incluindo **todos** os testes essenciais do recompilador e renderizador (`decode`, `dispatch`, `runtime`, `container`, `crypto`, `kirk`, `emit`, `hfps`, `io_open`, `vfpu`, `ctors`, `raster`, `guest_calls`, `module`, `window_mode`, `tex_upscale`, `tex_compress`, `vrr_probe`, `io_stat`, `ctrl_latch`, `hints`, `thread_mask`).

3. **O que precisou ser redefinido / ajustado (e descobertas importantes):**
   - **Flags CMake no Windows (`llvm-mingw`):** foi necessário adicionar `-DSDL_MAIN_HANDLED` (evita conflito de `SDL_main` em testes) e `-lpthread` no linker (winpthreads do MinGW). Vamos levar ambos para o `CMakeLists.txt` do Passo 3.
   - **PowerShell `ExecutionPolicy`:** o Windows local bloqueia `.ps1` por padrão (e não alteramos essa política global). Adicionamos `enter-env.bat` e invocamos os binários de `.venv\Scripts\` / `tools\bin\` diretamente pelos scripts Python.
   - **Build portátil do `pspdecrypt.exe` sem MSYS2 instalado:** baixamos apenas os 2 arquivos `.pkg.tar.zst` oficiais (`zlib` e `openssl` UCRT64), extraímos com `compression.zstd` do Python 3.14 em `tools/deps/pspdecrypt-ucrt64/` e linkamos estaticamente.
   - **Análise das 11 falhas no `ctest` do `psprecomp` (nenhuma indica problema no toolchain):**
     - `test_hle` (9): falha em `mkdtemp("/tmp/...")` (caminho Linux inexistente no Windows) + 1 NID divergente do fork.
     - `scheduler` e `thread_*` (9 testes): testes antigos do upstream `sp00nznet` que esperam `sceKernelWaitThreadEnd` retornar `0`, enquanto o fork `burnermanx` corrigiu para retornar `t->exit_status` (comportamento real do PSP). O próprio `emotionalsense-p3` não executa esses testes.
     - **`test_keymap` (DESCOBERTA VALIOSA PARA O PASSO 3!):** no Windows com SDL2 2.30.9, `SDL_GetKeyFromScancode`/`SDL_GetScancodeFromKey` retornam `0` se chamados **antes** de `SDL_Init(SDL_INIT_VIDEO)` (diferente do `sdl2-compat` no Linux). No Passo 3, garantiremos que a leitura/aplicação do `keymap.txt` aconteça com o subsistema de teclado inicializado (ou via `SDL_GetScancodeFromName`), evitando um bug silencioso de teclado no Windows!

4. **Prontidão para o Passo 2:** **GO** — ambiente 100% isolado, validado e pronto para extrair, descriptografar e analisar o `EBOOT.BIN` de Pop'n Music Portable 2 (`ULJM05959`).

---

## 8. Diário de Descobertas

### 2026-12-11 — Inspeção da ISO de Pop'n Music Portable 2 (`ULJM05959`)
Arquivo analisado: `isos/Pop'n Music Portable 2 (Japan).iso` (`1,541,537,792` bytes).
- **`PARAM.SFO`:** `TITLE = "pop'n music portable2"`, `DISC_ID = "ULJM05959"`, `APP_VER = "01.00"`, `PSP_SYSTEM_VER = "6.39"`.
- **Executável principal (`PSP_GAME/SYSDIR/EBOOT.BIN`):**
  - Único executável do jogo (**zero `.prx` extras em `USRDIR`** — excelente notícia para recompilação estática!).
  - Formato `~PSP`, nome interno `'PSPMain'`, tamanho descriptografado = **`1,282,005` bytes (~1,22 MB)**, key tag = **`0xD91613F0`** (tag padrão de firmware 6.20+/6.39 suportada pelo `pspdecrypt`).
  - `BOOT.BIN` está zerado (padrão de UMD comercial).
- **Mídia e Assets (`331` arquivos no total):**
  - **Zero vídeos `.pmf` dentro de `USRDIR`** (os únicos 2 `.pmf` são `ICON1.PMF` de menu XMB) -> provavelmente não depende de decodificação de vídeo H.264/PSMF (`sceMpeg`) no boot/gameplay!
  - **295 arquivos `.at3`** em `USRDIR/Sound/BGM_*.at3` (333 MiB) + `SoundSe.arc` (8 MiB) + `Rhythm.pak` (491 MiB) -> áudio em ATRAC3/ATRAC3+ (`sceAtrac3plus` / `sceAudio` / `sceSasCore`).
  - **14 arquivos `.arc`**, **5 `.pak`** (incluindo `INSDIR/RHYTHM.PAK` para Data Install) e tabelas `USRDIR/ccc/jis2ucs.bin` + `ucs2jis.bin` (conversão Shift-JIS/UCS).
- **Decisão de escopo MVP:** focar primeiro em rodar **Pop'n Music Portable 2** nativamente no Windows x64 fiel ao original (1x / sem melhorias gráficas ou mods), com **configuração de teclado** funcional para navegar e jogar.

### 2026-12-11 — Estudo Inicial da Referência (`emotionalsense-p3` & `psprecomp`)
- Clonados os repositórios de referência em [refs/emotionalsense-p3](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/emotionalsense-p3) e [refs/psprecomp](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/psprecomp) (commit pinado `21668801`).
- Confirmado que o `emotionalsense-p3` usa **MIT** no runtime/recompilador (`burnermanx/psprecomp`) e executa **`pspdecrypt` (GPL-3.0)** como processo separado.
- Confirmado que `game/hle_djmax.c` já traz implementações prontas (que servem de referência direta) para `sceUmdUser`, `Kernel_Library`, `sceRtc`, `sceUtility` (savedata/msgdialog), `sceVaudio`, `sceAtrac3plus` e `sceMpeg` (PSMF via FFmpeg `libavcodec`).
- Confirmado o mecanismo do **Android** (`scripts/android_build_deps.sh` + `RecompPipeline.kt` + `GameModulePackager.kt`): compilação on-device com Clang/LLD do Termux e empacotamento em mini-APK para respeitar W^X e alinhamento 16 KB.
- Auditado o ambiente Windows local: possui `git 2.56.0`, `Python 3.14.7` e `winget`; faltam `cmake`, `ninja`, `llvm-mingw` e bibliotecas (`SDL2`, `FFmpeg`, `pspdecrypt`).
- Aguardando o download das ISOs de Pop'n Music Portable 1 e 2 para iniciar a Fase 1 (ou podemos já preparar o ambiente da Fase 0 enquanto baixam!).

---

## 9. Resolução de Bugs Abertos (Prioridade Atual — Antes do Backlog)

> **Status:** Todos os 4 bugs reportados nos testes práticos do MVP Windows x64 foram **resolvidos e validados pelo usuário** em 2026-12-11. Pronto para fechar o Passo 5 (MVP) ou avançar para os itens do Backlog (Seção 10).

### Bug #1 — Música volta a tocar entre o fim da faixa e a tela de Score — **RESOLVIDO (2026-12-11)**
- **Sintoma reportado:** Ao terminar qualquer música, durante a transição entre o final da música e a chegada na tela de Score/Result, a música voltava a tocar novamente.
- **Causa raiz confirmada:** O motor de áudio do jogo ([popn2_funcs_012.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/work/gen/popn2_funcs_012.c#L4773-L4810)) chama incondicionalmente `sceAtracSetLoopNum(id, -1)` para *qualquer* `.at3`. No PSP real, `sceAtracSetLoopNum` retorna `0x80630021` e mantém `loop_num = 0` quando o arquivo não possui chunk RIFF `smpl` (caso das 265 faixas de gameplay/previews).
- **Correção aplicada em [game/hle_popn2.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/hle_popn2.c#L594-L826):** leitura do chunk `smpl`, retorno real em `sceAtracGetSoundSample` e recusa (`0x80630021`) em `sceAtracSetLoopNum` quando `!has_loop`. Validado em trace automatizado e confirmado pelo usuário no teste prático.

### Bug #2 — Corte seco no loop da música na tela de Result — **RESOLVIDO (2026-12-11)**
- **Sintoma reportado:** Na tela de Result, o loop da música tinha um corte seco perceptível em vez de um loop infinito contínuo.
- **Causa raiz confirmada:** O `hle_popn2.c` não respeitava o chunk `smpl` nem o atraso interno do decodificador ATRAC3+ do FFmpeg (`+184` amostras em `fact` de 3 palavras / `+368` em `fact` de 2 palavras), voltando para `pos = 0` e tocando ~52–101 ms de silêncio inicial + sobra final no ponto de loop, sem priming MDCT/IPQF.
- **Correção aplicada em [game/at3_dec.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/at3_dec.c) e [game/hle_popn2.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/hle_popn2.c#L594-L926):** decodificação sample-accurate respeitando `fact`/`smpl` + shift exato do FFmpeg, cache de frame e priming de 2 frames (`max_diff = 0`) no retorno do loop emendando `loop_end → loop_start` dentro do mesmo bloco de 2048 amostras. Confirmado pelo usuário no teste prático.

### Bug #3 — Verificação apurada de qualidade e sincronia (Música × Charts × Camadas de Som) — **RESOLVIDO / OK PARA USO (Monitorar para ajuste fino futuro — 2026-12-11)**
- **Sintoma reportado:** Sensação de leve dessincronia e diferença na sonoridade das músicas em relação ao original.
- **Arquitetura real de áudio mapeada no jogo ([popn2_funcs_012.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/work/gen/popn2_funcs_012.c#L3900-L4160), [popn2_funcs_013.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/work/gen/popn2_funcs_013.c#L153-L250), [L2749-L3050](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/work/gen/popn2_funcs_013.c#L2749-L3050)):**
  - **Camada 1 (`ch1`, `sceAtrac3plus` → `Sound/bt/*.at3`, blocos de `2048` samples):** base/acompanhamento (*backing track*). Todos os `293` arquivos `.at3` da ISO são `ATRAC3+` (`tag 0xFFFE`, `44100 Hz`, estéreo, `2048` samples/frame — zero ATRAC3 `0x0270`). Após cada `sceAudioOutputPannedBlocking(ch1)`, a thread ATRAC soma `out_n` em `292($s0)`.
  - **Sincronismo do Chart (`280($s0)`):** a thread principal (60 Hz) trava o relógio das notas em `288($s0) + 296($s0)` (onde `296($s0)` é o início do bloco de `2048` samples recém-enviado ao `ch1`).
  - **Camada 2 (`ch2`, `sceSasCore` → VAG ADPCM de `Rhythm.pak` / `SoundSe.arc`, blocos de `256` samples):** *keysounds* (melodia, instrumentos, percussão, vozes e SFX), com `pitch` calculado por `(vag_rate << 12) / 44100` (frequentemente 22–32 kHz, ex.: `0x0AE2` = 30 kHz), `SimpleADSR(0x000F, 0x5FC0)` no init, `SetADSR(flags=0xF, a=0x40000000, d=100, s=100, r=0x10000000)` em todo disparo e *reverb sends* sempre `0, 0`.
- **Causas raiz encontradas e corrigidas:**
  1. **Atraso inicial de `2416` samples (`54,8 ms`) nos `.at3` (`fact[2] + 184`):** já corrigido no Bug #2 em [game/hle_popn2.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/hle_popn2.c#L670-L715) (antes deslocava toda a BGM `54,8 ms` atrás dos charts e *keysounds*).
  2. **Dessincronia de ~64 ms entre `ch1` (BGM) e `ch2` (*keysounds*) em [refs/psprecomp/src/hle/audio_hist.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/psprecomp/src/hle/audio_hist.c#L220-L535):**
     - O `psprecomp` (calibrado para DJMAX) forçava um `g_target` único (`1817` frames) para todos os canais + `key_trim_for(256) = +512`, mantendo `ch2` com `52,2 ms` de fila enquanto `ch1` retornava `sceAudioOutputPannedBlocking` com o início do bloco já ~11,6 ms adiantado (~64 ms de defasagem total).
     - **Alterações aplicadas em `audio_hist.c`:**
       - `audio_buf_ms_cfg()` padrão desktop: `32 → 16` (WASAPI a `256` frames = `5,8 ms`, ainda sobrescrevível via `EMOTIONALSENSE_AUDIO_BUF_MS`).
       - `key_trim_for()` padrão: `512 → 0` (sobrescrevível via `EMOTIONALSENSE_KEY_TRIM=<frames>` para calibração futura entre camadas!).
       - Target **por canal** (`r->target`) imitando o DMA duplo do PSP: `ch2` (`block <= 512`) usa `g_dev_samples + JITTER_SAMPLES` (`608` frames, latência média medida **`12,1 ms`**); `ch1` (`block > 512`) arma em `r->block` (`2048`) e faz pacing em `r->block + g_dev_samples` (`2304` frames, deixando o início do bloco em `+2,9 ms` no retorno). Spread **BGM × Keysounds** caiu de **~64 ms → ~8 ms**; latência botão → *keysound* caiu de **~64 ms → ~15 ms**.
  3. **Bugs de qualidade/ADSR no `sceSasCore` ([refs/psprecomp/src/hle/sascore.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/psprecomp/src/hle/sascore.c#L50-L430)):**
     - `__sceSasSetSimpleADSR` ignorava `env1`/`env2` e forçava `attack=0x40000000/64`, `decay=0x40000000/512`, `sustain_level=0x30000000` (corte de 25% no volume). Agora decodifica os campos SPU reais (`ar`, `dr`, `sl`, `sr`, `rr`).
     - `__sceSasSetADSR` gravava `psp_arg(5)` (`sustainRate = 100`) no campo `sustain_level`, e `__sceSasSetSL` era stub. Corrigido para usar `sustain_rate` separado de `sustain_level` e registrado `hle_SetSL`.
     - Reamostragem em `render()` trocada de *nearest-neighbor* para **interpolação linear de 12 bits** contínua entre blocos VAG/PCM (eliminando aliasing em *keysounds* 22–32 kHz e mantendo *passthrough* exato em `pitch = 0x1000`).
     - `decode_block`: adicionada conformidade VAG (`shift > 12 -> 9` + arredondamento `+32 >> 6`) e mutex `g_sas_lock` em `render()` e setters.
  4. **Arredondamento PCM no decodificador ATRAC3+ ([game/at3_dec.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/at3_dec.c#L44-L48)):** `to_s16` alterado de truncamento para arredondamento `±0.5f`.
- **Validação e parâmetros de ajuste futuro:**
  - Teste em tempo real (`work/bug3_verify.log`): WASAPI `256/256` frames (`5,8 ms`), `ch2` com `6.251` blocos e `0` underruns (`lat = 12,1 ms`), `ch1` com `play = 0` underruns e `dropped = 0`.
  - **Alavancas já disponíveis sem recompilar se precisarmos ajustar sincronia no futuro:**
    - `EMOTIONALSENSE_KEY_TRIM=<frames>` — adianta/atrasa `ch2` (*keysounds*) em relação ao `ch1` (BGM), ~22,7 µs por frame (`44` frames ≈ `1 ms`).
    - `EMOTIONALSENSE_AUDIO_BUF_MS=16|32|40` e `EMOTIONALSENSE_AUDIO_LATENCY_MS=<ms>` — ajusta tamanho do buffer WASAPI/ring caso algum hardware apresente *underruns*.
    - Em código: `ch_target` de `ch1` (`r->block + g_dev_samples` em `audio_hist.c:447`) controla diretamente o avanço/atraso de `ch1` frente ao relógio `280($s0)` do chart, e `shift` (`184`/`368` em `hle_popn2.c:696`) controla o alinhamento do início do `.at3`.
  - **Avaliação do usuário (2026-12-11):** sincronia parece OK e boa o suficiente no momento (mantido registro detalhado para eventual ajuste fino futuro).

### Bug #4 — Tecla `Esc` não encerra o jogo — **RESOLVIDO (2026-12-11)**
- **Sintoma reportado:** Pressionar `Esc` não fechava a janela do jogo.
- **Causa raiz confirmada ([refs/psprecomp/src/window.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/refs/psprecomp/src/window.c#L1463-L1464)):** no `psprecomp`, `SDLK_ESCAPE` incrementa `g_esc` (lido via `psp_window_take_escape()`), e o `game/host.c` ainda não consumia esse contador.
- **Correção aplicada em [game/host.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/host.c):** o loop principal agora verifica `psp_window_take_escape() > 0`, chama `psp_window_request_close()` e encerra de forma limpa, mantendo `window.c` pronto para o futuro Menu Overlay In-Game. Confirmado pelo usuário no teste prático.

### Feature — Controle Duplo: Joystick Tradicional + Modo Arcade (Teclado `CFVGBHNJM` + HID) — **IMPLEMENTADO (2026-12-12, aguardando teste do usuário)**
- **Checkpoint anterior preservado:** commit `08949d8`, tag git `mvp-windows-v1`.
- **Arquivos:**
  - [game/popn_input.c](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/popn_input.c) / [popn_input.h](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/game/popn_input.h) — camada unificada (config, detecção de cena, tradução, anti-ghosting, testes).
  - [controls.cfg](file:///c:/Rising%20Flow/Jogos/Pop'n%20Music%20Recomp/controls.cfg) — configuração editável (copiado para `build/game/` no build).
  - `refs/psprecomp/src/window.c` + `include/psprecomp/window.h` — extensões genéricas: abre `SDL_Joystick` HID bruto (hot-plug), classificador de dispositivo, hook de input pós-amostragem, callback de hotkey (F6). Incluído em `scripts/patches/psprecomp-popn2.patch`.
- **Comportamento:**
  - Joystick tradicional (`SDL_GameController`) = sempre 1:1 PSP (menus e gameplay).
  - Teclado `CFVGBHNJM` + controle arcade HID = mesma camada de 9 botões:
    - **Gameplay ativo:** 9 lanes (`LEFT, L, DOWN, UP, SQUARE, TRI, CROSS, R, CIRCLE`) — serve 9B/7B/5B ao mesmo tempo; lê a tabela viva de Key Config em `0x000F40E8`. Z/X/A/S/Q/W são silenciados no gameplay (anti fat-finger), START/SELECT seguem ativos.
    - **Menus/Pausa:** Vermelho=○, Azuis=Cima/Baixo, Verdes=L/R (pastas), Amarelos=Esq/Dir, Branco E=×, Branco D=△. Setas/Enter continuam funcionando em paralelo.
    - Anti-ghosting: botão segurado durante a troca Menu↔Gameplay é ignorado até ser solto.
  - `F6` alterna override: AUTO → FORCAR GAMEPLAY → FORCAR MENU.
- **Endereços de RAM verificados (ULJM05959):**
  - `0x001328B0` = ponteiro da cena ativa; `*(cena+40)` = vtable; `0x000F6F18` = vtable da cena de Ritmo (gameplay).
  - `*(cena+0)` = estado da cena (0..3 carregando, **4 = tocando**, 5/6 = saída/pausa→resultado).
  - `*(cena+260)` (= `*(0x00199230)+736`) = bloco de status do ritmo: `+0` quit, `+4` pausa (3 = pausado), `+12` fase (1..3 durante a música).
  - Gameplay ativo = vtable de Ritmo **e** estado 4 **e** pausa 0 **e** fase ≠ 0.
  - Tabelas de lanes em `eboot.elf`: 9B `0xEC3C4`, 7B `0xEC3E8`, 5B `0xEC40C`; leitura via `psp_func_000750F4`.
  - Music Select (`popn2_funcs_044.c`): UP/DOWN = música, LEFT/RIGHT = dificuldade, L/R = pasta, ○ = confirmar, △ = alternar, □ = opção.
- **Testes:**
  - `popn2-game.exe --test-controls` → **34/34 OK** (lanes individuais, acorde de 9 teclas, navegação arcade, HID em menus/gameplay, mistura simultânea de dispositivos, anti-ghosting, classificador Xbox/PS5/HID/ASC nomeado, Key Config customizada, Alt+Enter).
  - Trace ao vivo (`POPN2_TRACE_SCENE=1`): Title/Menus=MENU → Ritmo estado 4 fase 1..3 = GAMEPLAY → START no meio da música = MENU → retorno ao Music Select = MENU. `bad_mem=0`, `unimpl_hle=0`.
  - Diagnóstico: `--list-controllers`, `--monitor-hid <seg>` (mostra `b0`, `b1`... ao apertar no controle arcade).
- **Pendente:** teste prático do usuário com teclado/controle; confirmar índices `bN` de um controle arcade real via `--monitor-hid`.

---

## 10. Backlog de Melhorias Futuras (Documentado — Ainda Não Executado)

> **Status:** Levantamento de requisitos e sugestões registrado após a validação prática positiva do Passo 4 pelo usuário no Windows x64 (2026-12-11). **Guardado como backlog** — nenhuma melhoria abaixo será executada antes da resolução dos bugs da Seção 9 e aprovação prévia passo a passo.

### 10.1 Requisitos Definidos pelo Usuário

1. **Modo de Controle Arcade (Navegação estilo Pop'n Music Arcade para controle dedicado):** — **IMPLEMENTADO em 2026-12-12 (ver Seção 9, "Feature — Controle Duplo")**
   - **Objetivo:** permitir alternar entre a navegação padrão de PSP (`D-Pad` + `○`/`×`) e uma navegação no estilo dos gabinetes/controles dedicados de **Pop'n Music Arcade** (ASC de 9 botões coloridos), sem precisar largar o controle arcade nos menus.
   - **Direção técnica:**
     - Chave alternável entre **Modo PSP** e **Modo Arcade** (manual no menu/atalho ou automática ao detectar o perfil do controle dedicado).
     - Na interceptação de `sceCtrlReadBufferPositive` + detecção do estado do jogo em memória (**tela de menu** vs **gameplay ativo**), traduzir automaticamente os 9 botões físicos do ASC:
       - **Nos menus:** botões configuráveis ao estilo arcade (ex.: azuis 4/6 ou verdes 3/7 = Esquerda/Direita/Cima/Baixo; vermelho 5 = Confirmar `○`; branco esquerdo 1 = Voltar `×`; amarelos 2/8 = trocar categoria/opções/`L`/`R`).
       - **No gameplay:** mapeamento direto 1:1 para as 5/7/9 faixas sem interferência da camada de menus.
     - Garantir suporte a **controles arcade HID/DirectInput genéricos** (ex.: Gamo2/DAO, YuanCon, Sanwa, adaptadores PS2→USB), que normalmente aparecem via `SDL_Joystick` bruto em vez de `SDL_GameController` (XInput).

2. **Configurador Visual de Keymap (Teclado + Joystick/Controle em paralelo):**
   - **Objetivo:** substituir a edição manual de `keymap.txt` por uma interface visual simples para mapear **teclado e joystick/controle simultaneamente** (ambos funcionando em paralelo a qualquer momento).
   - **Direção técnica:**
     - Aproveitar a infraestrutura já existente no `psprecomp` (captura interativa de tecla `g_capture` / `psp_window_capture_key`, suporte a múltiplos pads e bindings simultâneos) para criar um **overlay visual in-game** mostrando o layout PSP e o layout **Pop'n 9 botões** lado a lado, com feedback visual em tempo real dos botões pressionados.
     - Suportar múltiplos bindings por ação (`Teclado + Controle` ativos juntos, e múltiplos perfis salvos: *Teclado*, *Gamepad PSP*, *Controle Arcade Pop'n*).

3. **Aumento de Resolução do Jogo:**
   - **Contexto técnico:** Pop'n Music Portable 2 é predominantemente 2D (sprites/UI desenhados para 480×272).
   - **Frentes técnicas combináveis (já suportadas pela base do `psprecomp` em `render_vulkan.c`):**
     1. **Resolução interna Vulkan (`psp_render_scale` 2x/3x/4x + MSAA `psp_render_aa`):** melhora imediatamente bordas, geometria, rotações, escalas de sprites e efeitos 3D/partículas.
     2. **Pacotes de Texturas HD / Upscaling (`EMOTIONALSENSE_TEX_PACK` + `BC7`):** substituição de sprites, personagens, *pop-kuns* e fontes por hash na GPU (2x/4x), sem alterar a ISO.
     3. **Opções de apresentação:** *integer scaling*, filtro nítido (*Nearest* / *Sharp-Bilinear*) ou filtro suave/LCD PSP preservando a proporção em 1080p/1440p/4K.

4. **Configuração de Offset (Áudio / Visual) — *Baixíssima prioridade*:**
   - Ajuste fino manual em milissegundos (`±ms`, ex.: `-100 ms` a `+100 ms`) para compensar latência de monitores, TVs ou fones Bluetooth.
   - Tecnicamente limpo de implementar no futuro porque controlamos diretamente `sceRtcGetTick`, o stream `sceAtrac3plus` e o buffer de áudio (`EMOTIONALSENSE_AUDIO_BUF_MS`).

5. **Adicionar Músicas do Pop'n Music Portable 1 sem afetar o Portable 2 (100% BYOD):**
   - **Objetivo:** trazer o catálogo do **Pop'n Music Portable 1 (`ULJM05605`)** para dentro da engine/interface do **Portable 2** a partir da ISO original do usuário, **sem sobrescrever nem afetar** arquivos, músicas ou o save base do Portable 2.
   - **Descoberta promissora já vista nos logs do Passo 4:** no boot, Pop'n Music Portable 2 executa `sceIoDopen("ms0:/PSP/GAME/ULJM05959/")` **16 vezes** procurando **pacotes de músicas DLC** (via `scePspNpDrm_user`).
   - **Duas arquiteturas limpas a investigar:**
     - **Rota A (Expansão via sistema nativo de DLC):** converter/montar localmente (BYOD) as faixas do Portable 1 (`.at3` + charts + banners + personagens) no formato de DLC do Portable 2 e interceptar `scePspNpDrm` no HLE para carregar sem DRM direto de uma pasta de expansão ativável/desativável.
     - **Rota B (VFS Overlay + extensão de tabela em RAM):** anexar as músicas dinamicamente em memória mantendo os `.pak`/`.arc` do Portable 2 intocados e usando slot/backup isolado de `POP2DAT` quando o pack estiver ativo para proteger o save original.

6. **Solução para Tradução do Jogo (PT-BR / EN):**
   - **Arquitetura não-destrutiva em camadas (via pasta externa `mods/lang/`, sem modificar a ISO):**
     1. **Overlay de arquivos no HLE de I/O (`psprecomp`):** interceptar `sceIoOpen`/`sceIoRead` para substituir tabelas de texto/menus (com arquivos externos legíveis como JSON/TSV e fallback automático para o japonês original).
     2. **Substituição de texturas por hash (Vulkan):** para textos gráficos desenhados como sprites (banners de modo, botões, títulos de tela).
     3. **Suporte a acentuação latina (PT-BR):** inspecionar o atlas de glifos da fonte bitmap interna do jogo (e `jis2ucs.bin`/`ucs2jis.bin`) para suportar `á, é, í, ó, ú, â, ê, ô, ã, õ, ç` ou injetar renderização de fonte UTF-8 via hook.

---

### 10.2 Sugestões Adicionais (Inspiradas em `emotionalsense-p3`, `N64Recomp` e Jogos de Ritmo PC)

Todas opcionais e configuráveis para preservar o modo 100% fiel ao PSP quando desejado:

1. **Menu Overlay In-Game Unificado (`Esc`):**
   - Centraliza todas as configurações sem fechar o jogo nem editar arquivos `.txt`: remapeamento visual (teclado + joystick/arcade), Modo PSP ↔ Modo Arcade, resolução/filtro, volume, idioma/tradução e *Sair*.
2. **Desbloqueio de SOCD / 9 Botões Simultâneos no `sceCtrl`:**
   - No hardware do PSP, pistas do modo **9 botões** usam direções opostas do D-Pad (`Left+Right` ou `Up+Down`), impossíveis fisicamente no D-Pad original. Garantir que teclado e controle arcade permitam pressionar **todos os 9 botões simultaneamente sem cancelamento** evita erros injustos em acordes pesados.
3. **Suporte a Alta Taxa de Quadros (120 / 144 / 240 Hz) + Input High-Polling:**
   - Inspirado no módulo `hfps.c` do `emotionalsense-p3`/`psprecomp`: interpolar a queda dos *pop-kuns* em monitores de 120–240 Hz e desacoplar o polling de input do VBlank (1000 Hz) reduz o *input lag* e melhora a leitura em `HI-SPEED`, mantendo lógica, BPM e janelas de julgamento 100% fiéis aos 60 Hz originais.
4. **Áudio de Baixa Latência (WASAPI / Buffer configurável + Controle de Volume):**
   - Expor controle de volume master e opção de buffer reduzido (ex.: 32 ms → 16 ms / 10 ms via `EMOTIONALSENSE_AUDIO_BUF_MS`) para resposta nível arcade nos *keysounds* e efeitos SAS.
5. **Layouts Independentes por Modo (5 / 7 / 9 Botões) com Troca Automática:**
   - Permitir salvar mapeamentos distintos para 5B, 7B e 9B no teclado (ex.: `D F Space J K` no 5B e `Z S X D C F V G B` no 9B) com troca automática ao iniciar a música.
6. **HUD Opcional de Precisão (`FAST` / `SLOW`) e Estatísticas de Partida:**
   - Desligado por padrão (modo purista): indicador discreto de *Early/Late*, erro médio em ms e resumo de julgamentos lendo direto da RAM do jogo — também ajuda a calibrar o offset.
7. **Qualidade de Vida em Gameplay (Quick Restart / Modo Treino):**
   - Atalho de reinício rápido de música sem voltar para Loading/Music Select e, futuramente, modo treino (repetir trecho / velocidade ajustável).
8. **Backup Automático de Save (`POP2DAT`) + Pasta `user/` Portátil:**
   - Backups rotativos automáticos de `POP2DAT` antes de gravar (protegendo recordes e progresso do *Party Mode* ao testar mods/packs do Portable 1) e compatibilidade opcional com saves do PPSSPP.
9. **Versionamento dos Patches do `psprecomp` (`scripts/patches/`):**
   - Salvar os 5 patches locais já aplicados em `refs/psprecomp` (`src/vfpu.c`, `src/hle/threadman.c`, `src/hle/display.c`, `src/hle/sascore.c`, `src/hle/audio_hist.c`) como arquivos `.patch` reproduzíveis aplicados automaticamente pelo `scripts/setup_env.py`.
10. **Empacotamento Limpo de Execução no Windows + Discord Rich Presence (Opcional):**
    - Atalho/executável limpo sem janela de console preta no fundo no uso normal (mantendo console com `--debug`) e exibição opcional no Discord da música atual, modo (5/7/9B) e personagem.
