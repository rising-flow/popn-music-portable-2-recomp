# Pop'n Music Portable 2 Recomp (`ULJM05959`)

Projeto pessoal de recompilação estática nativa de **Pop'n Music Portable 2** (PSP) para **Windows x64** (com suporte a **Android** planejado futuramente), focado em baixa latência, polling de controles a **1000 Hz** e **configuração independente de timing (Audio Offset & Visual Offset)**.

> **AVISO IMPORTANTE:** Este projeto é **100% gratuito e open-source (BYOD — Bring Your Own Dump)**.
> Se você pagou por este jogo ou recompilação, você foi enganado!
> **Nenhum arquivo original/copyrighted do jogo está incluído neste repositório ou nas releases.** Você precisa fornecer sua própria ISO de *Pop'n Music Portable 2 (Japan) [`ULJM05959`]*.

---

## Principais Recursos (Beta v0.1)

- **Execução nativa Windows x64 + Vulkan + WASAPI** (sem emulador, zero dependências externas).
- **Modos funcionais:** Free Play, Party Mode (incluindo sala inicial, mapa da cidade e missões), Battle e Training.
- **Sincronia & Timing Calibrados:** ajuste independente de **Audio Offset (ms)** e **Visual Offset (ms)** no Overlay (de `1` em `1 ms`, ou `5` em `5 ms` segurando `Shift`), sem alterar a janela de *judgement*.
- **Controles Unificados (1000 Hz):** suporte simultâneo a:
  - **Teclado Arcade (9 botões):** `C F V G B H N J M` (`Enter` = Start, `Backspace` = Select, Setas = Navegação)
  - **Controle Arcade HID USB:** DAO / Gamo2 / YuanCon / Sanwa (mapeável no Overlay com indicador visual de 9 cores)
  - **Joysticks tradicionais:** Xbox / PlayStation / Switch
- **Menu Overlay In-Game (`Esc`):**
  - 100% navegável via teclado, controle tradicional ou controle arcade.
  - **Key Config** (Teclado + HID USB), **Sincronia / Offset**, **Áudio** (Volume Master + Buffer WASAPI), **Vídeo** (Janela / Sem Borda / Tela Cheia + VSync).
  - **Gerenciador de Saves (5 Slots):** crie, troque, delete perfis independentes ou ative **Full Unlock (100%)** (todas as músicas, personagens e itens liberados) com auto-reset limpo para a tela inicial.
  - **Reiniciar Jogo (Reset)** direto do menu.

---

## Como Jogar (Download da Beta v0.1)

1. Baixe o arquivo `popn2-recomp-v0.1-win64.zip` na aba [**Releases**](../../releases).
2. Extraia em qualquer pasta do seu PC (Windows 10/11 x64 com driver Vulkan).
3. Arraste sua ISO de *Pop'n Music Portable 2 (`ULJM05959`)* em cima de **`Setup_ISO.bat`** (ou coloque o arquivo `.iso` na mesma pasta e execute `Setup_ISO.bat`).
4. Após a extração concluir, abra **`Play.bat`** (ou `popn2-game.exe`).

---

## Controles Padrão (Teclado Arcade)

| Tecla | Botão Pop'n | Gameplay (9B) | Menus |
| :---: | :--- | :--- | :--- |
| `C` | Branco Esquerdo | Lane 1 | Voltar (`X`) |
| `F` | Amarelo Esquerdo | Lane 2 | `L` (Dificuldade) |
| `V` | Verde Esquerdo | Lane 3 | Esquerda |
| `G` | Azul Esquerdo | Lane 4 | Cima |
| `B` | Vermelho Centro | Lane 5 | Confirmar (`O`) |
| `H` | Azul Direito | Lane 6 | Baixo |
| `N` | Verde Direito | Lane 7 | Direita |
| `J` | Amarelo Direito | Lane 8 | `R` (Dificuldade) |
| `M` | Branco Direito | Lane 9 | Triângulo / Party-Item |
| `Esc` | Overlay | Abre / Fecha o Menu do Recomp | |

---

## Roadmap

- [x] Recompilação estática nativa Windows x64 + Vulkan + WASAPI
- [x] Controles Arcade 9B (Teclado + HID USB) e Joystick tradicional a 1000 Hz
- [x] Overlay completo com Audio Offset & Visual Offset independentes
- [x] Party Mode (correção automática de `MapInit.arc`)
- [x] Gerenciador de 5 Saves + Full Unlock (100%) + Reset limpo
- [ ] Port para **Android** (APK nativo com suporte a controles USB/Bluetooth e configuração de timing)
- [ ] Suporte a **120 FPS** sem alterar animações ou timing
- [ ] Pack BYOD **Pop'n Music Portable 1** (Omnimix)
- [ ] Tradução PT-BR / EN via overlay sem modificar a ISO
