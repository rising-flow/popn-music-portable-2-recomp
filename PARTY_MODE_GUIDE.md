# Pop'n Music Portable 2 Recomp — Plano de Ação: Party Mode

> Documento dedicado à investigação e correção dos bugs no **Party Mode** (mapa da cidade, navegação/controles e tela de Party/Item).

---

## 1. Sintomas Reportados (com base nos prints e testes do usuário)

1. **Sala inicial do Party Mode:** OK (`B` avança diálogos, `V`/`G`/`H`/`N` movimentam o personagem normalmente).
2. **Mapa da Cidade (ao sair da sala):**
   - **Problema visual:** a camada do mapa aparece **deslocada para baixo e para a direita** (faixa preta ~18 px no topo e ~45 px à esquerda), enquanto o HUD 2D (`POP-LV 01`, `0000 pts`, Mimi) está alinhado normalmente na tela `480×272`.
   - **Marcadores / Personagem no mapa:** o personagem/cursor e ícones de missão no mapa não aparecem ou ficam fora de posição.
   - **Navegação e entrada em missões:** o personagem não anda pelo mapa e não é possível entrar em missões apertando os botões.
   - *(Comportamentos que já funcionam no mapa: `C` volta, `G` oculta/mostra HUD).*
3. **Tela de Party / Itens (acessível pelo `M`):**
   - Abre corretamente (`LV01 レジェンズパーティ` + slots `?` de itens ainda não desbloqueados no início do modo), mas nada responde ao tentar interagir.

---

## 2. Hipóteses Técnicas Principais

1. **Renderização do Mapa (`refs/psprecomp/src/hle/ge.c` / `render_vulkan.c`):**
   - O HUD usa modo `THROUGH` (2D em pixels), por isso está alinhado em `(0, 0)`.
   - O mapa e os pinos de missão provavelmente usam **modo transformado (3D/orto)** (`GE_XSCALE`, `GE_XPOS`, `GE_OFFSETX/Y`, matrizes World/View/Projection) ou **skinning/clipping** — onde `ge.c` (linha 462) explicitamente não implementa *near-plane clipping*, *texture matrix* ou *skinning* (`VT_WEIGHT`), ou aplica `OFFSETX/Y` diferente do esperado pelo mapa.
2. **Controles no Mapa do Party Mode (`game/popn_input.c` + cena do mapa em `work/gen/`):**
   - No PSP original, o mapa do Party Mode pode ler o **Analógico Esquerdo (`Lx`/`Ly`)** (enquanto `VGHN` hoje envia apenas **D-Pad** `LEFT`/`UP`/`DOWN`/`RIGHT`), além de usar botões específicos (`SQUARE` / `CIRCLE` / `START`) que precisam ser verificados na cena do mapa.
   - O fato de **`G` (`UP` no modo arcade)** estar ocultando o HUD sugere que ou o mapa usa `UP`/`TRIANGLE`/`SQUARE` de forma diferente, ou o mapa lê um mapeamento próprio.

---

## 3. Plano de Ação em Blocos

### Bloco 1 — Diagnóstico Exato (GE + Controles da Cena do Mapa) — **CONCLUÍDO**
- [x] Dump `f9_ge_frame.txt` confirmou que o mapa é 100% 2D (`THROUGH`, 15 sprites, zero bugs de Vulkan/GE).
- [x] Dump `f9_scene.txt` revelou a causa raiz exata em RAM: `map_wh=(0.00, 0.00)`, `pos=(-1.00, -1.00)`, `active_tile_sprites=0`, `mo->grid=0x001343B8` todo zerado no `POP2DAT` (`0x01000..0x18000` = 0 bytes não-zero!).
- [x] **Causa raiz confirmada em [game/hle_popn2.c](game/hle_popn2.c):** no primeiro boot (sem `POP2DAT`), o jogo abre `sceUtilityMsgDialog` perguntando *"Criar novo save? (Sim/Não)"* e lê `SceUtilityMsgDialogParams.buttonPressed` em `params + 0x240` (`0x00005C28`). Como `hle_MsgDialogInitStart` deixava `params + 0x240 = 0`, o jogo entendia **"Não"** e pulava `0x0001FD80` (`MSICON.pak` → `0x0001B95C` → `MSICON/MapInit.arc`), deixando todos os 6 mapas do Party Mode (`MyTown`, `NorthEurope`, `SouthLand`, `Japan`, `Space`, `TimeGorge`) zerados (`0×0`) para sempre no `POP2DAT`!

### Bloco 2 — Correção da Inicialização do Save/Mapas do Party Mode — **CONCLUÍDO**
- [x] Corrigido `hle_MsgDialogInitStart` em [game/hle_popn2.c](game/hle_popn2.c#L506-L517) para gravar `params + 0x240 = 1` (`PSP_UTILITY_MSGDIALOG_RESULT_YES1`).
- [x] Backup do `POP2DAT` antigo salvo em `work/POP2DAT.user_bak` e removido o `POP2DAT` corrompido para o jogo gerar um save limpo com todos os 6 mapas populados de `MSICON/MapInit.arc`.
- [ ] **Aguardando teste prático do usuário** no Party Mode (Mapa da cidade, navegação `VGHN`, entrada em missões e tela `PARTY/ITEM`).

### Bloco 3 — Correção dos Controles no Mapa e Tela Party/Item
- [ ] Se o mapa exigir **Analógico Esquerdo (`Lx`/`Ly`)** para mover o personagem/cursor: na camada de menu do `popn_input.c` (ou especificamente na cena do mapa), espelhar `V`/`G`/`H`/`N` (e setas) também no eixo analógico `ax`/`ay` (sem afetar o Free Play!).
- [ ] Verificar e ajustar botões de confirmação/missão/HUD na cena do mapa e na tela `PARTY/ITEM` preservando 100% do comportamento atual do **Free Play** e da **sala inicial**.

### Bloco 4 — Validação Prática & Checkpoint
- [ ] Testar fluxo completo do Party Mode: Sala inicial → Mapa da cidade → Navegar pelo mapa → Abrir tela Party/Item → Entrar e jogar uma missão → Voltar ao mapa.
- [ ] Atualizar `scripts/patches/psprecomp-popn2.patch` e commitar no Git.
