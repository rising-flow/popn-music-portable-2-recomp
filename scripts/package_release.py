#!/usr/bin/env python3
"""Package a clean BYOD Windows x64 release folder under release/<version>/."""

from __future__ import annotations

import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD_GAME = ROOT / "build" / "game"
TOOLS_BIN = ROOT / "tools" / "bin"

GAME_FILES = [
    "popn2-game.exe",
    "SDL2.dll",
    "avcodec-62.dll",
    "avutil-60.dll",
    "swresample-6.dll",
    "libwinpthread-1.dll",
    "controls.cfg",
    "keymap.txt",
]

TOOL_FILES = [
    "pspdecrypt.exe",
    "es_prxreloc.exe",
]

EXTRACT_ISO_PS1 = r'''param(
    [string]$IsoPath = ""
)

$ErrorActionPreference = "Stop"
$ReleaseDir = Split-Path -Parent $PSScriptRoot
$ToolsDir   = $PSScriptRoot
$DataDir    = Join-Path $ReleaseDir "data"
$DiscDir    = Join-Path $DataDir "disc"
$ModDir     = Join-Path $DataDir "module"
$MsDir      = Join-Path $DataDir "ms"

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  Pop'n Music Portable 2 Recomp (ULJM05959) - Setup ISO"      -ForegroundColor Cyan
Write-Host "  100% GRATUITO / OPEN-SOURCE (BYOD - Bring Your Own Dump)"   -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host ""

if (-not $IsoPath) {
    $found = Get-ChildItem -Path $ReleaseDir -Filter "*.iso" -File | Select-Object -First 1
    if ($found) {
        $IsoPath = $found.FullName
        Write-Host "[info] ISO encontrada na pasta: $($found.Name)"
    } else {
        Write-Host "[ERRO] Nenhuma ISO informada." -ForegroundColor Red
        Write-Host "Como usar:"
        Write-Host "  1) Arraste seu arquivo .iso de Pop'n Music Portable 2 (ULJM05959) em cima do Setup_ISO.bat"
        Write-Host "  OU"
        Write-Host "  2) Copie o arquivo .iso para esta pasta e execute Setup_ISO.bat novamente."
        exit 1
    }
}

if (-not (Test-Path -LiteralPath $IsoPath)) {
    Write-Host "[ERRO] Arquivo nao encontrado: $IsoPath" -ForegroundColor Red
    exit 1
}

New-Item -ItemType Directory -Force -Path $DiscDir, $ModDir, $MsDir | Out-Null

$SECTOR = 2048
$fs = [System.IO.File]::OpenRead($IsoPath)
try {
    $pvd = New-Object byte[] $SECTOR
    [void]$fs.Seek(16 * $SECTOR, [System.IO.SeekOrigin]::Begin)
    [void]$fs.Read($pvd, 0, $SECTOR)
    $magic = [System.Text.Encoding]::ASCII.GetString($pvd, 1, 5)
    if ($pvd[0] -ne 1 -or $magic -ne "CD001") {
        throw "Arquivo nao e uma imagem ISO9660 valida."
    }

    $rootLba  = [BitConverter]::ToUInt32($pvd, 156 + 2)
    $rootSize = [BitConverter]::ToUInt32($pvd, 156 + 10)

    $files = New-Object System.Collections.Generic.List[object]
    $seen  = New-Object System.Collections.Generic.HashSet[uint32]

    function Walk-IsoDir([uint32]$lba, [uint32]$size, [string]$prefix) {
        if (-not $seen.Add($lba)) { return }
        $buf = New-Object byte[] $size
        [void]$fs.Seek([int64]$lba * $SECTOR, [System.IO.SeekOrigin]::Begin)
        [void]$fs.Read($buf, 0, $size)
        $pos = 0
        while ($pos -lt $size) {
            $ln = $buf[$pos]
            if ($ln -eq 0) {
                $pos = ([int][Math]::Floor($pos / $SECTOR) + 1) * $SECTOR
                continue
            }
            $eLba  = [BitConverter]::ToUInt32($buf, $pos + 2)
            $eSize = [BitConverter]::ToUInt32($buf, $pos + 10)
            $flags = $buf[$pos + 25]
            $nlen  = $buf[$pos + 32]
            if ($nlen -eq 1 -and ($buf[$pos + 33] -eq 0 -or $buf[$pos + 33] -eq 1)) {
                $pos += $ln
                continue
            }
            $name = [System.Text.Encoding]::ASCII.GetString($buf, $pos + 33, $nlen).Split(';')[0]
            $rel  = if ($prefix) { "$prefix/$name" } else { $name }
            $isDir = (($flags -band 2) -ne 0)
            if ($isDir) {
                Walk-IsoDir $eLba $eSize $rel
            } else {
                $files.Add([PSCustomObject]@{ Path = $rel; Lba = $eLba; Size = $eSize })
            }
            $pos += $ln
        }
    }

    Write-Host "[1/3] Lendo indice da ISO..."
    Walk-IsoDir $rootLba $rootSize ""
    Write-Host "      $($files.Count) arquivos encontrados. Extraindo para data\disc\..."

    $copyBuf = New-Object byte[] (4 * 1024 * 1024)
    $idx = 0
    foreach ($f in $files) {
        $idx++
        $dest = Join-Path $DiscDir ($f.Path -replace '/', '\')
        $destParent = Split-Path -Parent $dest
        if (-not (Test-Path -LiteralPath $destParent)) {
            New-Item -ItemType Directory -Force -Path $destParent | Out-Null
        }
        if ((Test-Path -LiteralPath $dest) -and ((Get-Item -LiteralPath $dest).Length -eq $f.Size)) {
            continue
        }
        [void]$fs.Seek([int64]$f.Lba * $SECTOR, [System.IO.SeekOrigin]::Begin)
        $out = [System.IO.File]::Create($dest)
        try {
            $rem = [int64]$f.Size
            while ($rem -gt 0) {
                $toRead = [int][Math]::Min($rem, $copyBuf.Length)
                $got = $fs.Read($copyBuf, 0, $toRead)
                if ($got -le 0) { break }
                $out.Write($copyBuf, 0, $got)
                $rem -= $got
            }
        } finally {
            $out.Dispose()
        }
        if (($idx % 25) -eq 0 -or $idx -eq $files.Count) {
            Write-Host "      Progresso: $idx / $($files.Count) arquivos..."
        }
    }
} finally {
    $fs.Dispose()
}

$sfoPath = Join-Path $DiscDir "PSP_GAME\PARAM.SFO"
if (-not (Test-Path -LiteralPath $sfoPath)) {
    throw "PARAM.SFO nao encontrado na ISO. Verifique se esta e a ISO correta."
}
$sfoBytes = [System.IO.File]::ReadAllBytes($sfoPath)
$sfoText  = [System.Text.Encoding]::ASCII.GetString($sfoBytes)
if ($sfoText -notmatch "ULJM05959") {
    Write-Host "[AVISO] DISC_ID ULJM05959 nao detectado em PARAM.SFO! Esta release e para Pop'n Music Portable 2 (Japan) [ULJM05959]." -ForegroundColor Yellow
}

$ebootPath = Join-Path $DiscDir "PSP_GAME\SYSDIR\EBOOT.BIN"
$rawElf    = Join-Path $ModDir "eboot.raw.elf"
$finalElf  = Join-Path $ModDir "eboot.elf"
$pspDec    = Join-Path $ToolsDir "pspdecrypt.exe"
$prxReloc  = Join-Path $ToolsDir "es_prxreloc.exe"

Write-Host "[2/3] Descriptografando EBOOT.BIN..."
& $pspDec $ebootPath -o $rawElf
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $rawElf)) {
    throw "Falha no pspdecrypt.exe (codigo $LASTEXITCODE)."
}

Write-Host "[3/3] Relocando ELF -> data\module\eboot.elf..."
$elfHdr = [System.IO.File]::ReadAllBytes($rawElf)
$eType  = [BitConverter]::ToUInt16($elfHdr, 16)
if ($eType -eq 0xFFA0) {
    & $prxReloc $rawElf $finalElf
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $finalElf)) {
        throw "Falha no es_prxreloc.exe (codigo $LASTEXITCODE)."
    }
} else {
    Copy-Item -Force -LiteralPath $rawElf -Destination $finalElf
}
Remove-Item -Force -ErrorAction SilentlyContinue -LiteralPath $rawElf

Write-Host ""
Write-Host "[OK] Preparacao concluida com sucesso!" -ForegroundColor Green
Write-Host "     Agora basta abrir Play.bat (ou popn2-game.exe) para jogar!" -ForegroundColor Green
'''

SETUP_ISO_BAT = r'''@echo off
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\extract_iso.ps1" "%~1"
echo.
pause
'''

PLAY_BAT = r'''@echo off
setlocal
cd /d "%~dp0"
if not exist "data\module\eboot.elf" (
    echo ============================================================
    echo   Pop'n Music Portable 2 Recomp - Arquivos da ISO ausentes!
    echo ============================================================
    echo.
    echo Arraste sua ISO de Pop'n Music Portable 2 (ULJM05959)
    echo em cima do arquivo Setup_ISO.bat (ou coloque a ISO nesta pasta
    echo e execute Setup_ISO.bat) antes de jogar.
    echo.
    pause
    exit /b 1
)
start "" "%~dp0popn2-game.exe" --data "%~dp0data"
'''

README_TXT = r'''======================================================================
  Pop'n Music Portable 2 Recomp (ULJM05959) - Beta v0.1 (Windows x64)
======================================================================

AVISO IMPORTANTE:
  Este projeto e 100% GRATUITO e OPEN-SOURCE.
  Se voce pagou por este jogo/recomp, voce foi enganado!
  Nenhum arquivo original/copyrighted do jogo esta incluido neste pacote.
  Voce precisa fornecer seu proprio dump/ISO de:
    Pop'n Music Portable 2 (Japan) [ULJM05959]

----------------------------------------------------------------------
1. INSTALACAO RAPIDA (1 VEZ SO)
----------------------------------------------------------------------
  1) Extraia esta pasta em qualquer local do seu PC.
  2) Arraste sua ISO de Pop'n Music Portable 2 (ULJM05959) em cima
     do arquivo "Setup_ISO.bat" (ou coloque o arquivo .iso nesta pasta
     e de dois cliques em "Setup_ISO.bat").
  3) Aguarde a extracao concluir (~10-20 segundos).
  4) Abra "Play.bat" (ou "popn2-game.exe") para jogar!

  Requisitos: Windows 10/11 x64 com driver de video compativel com Vulkan.
  Nao precisa instalar Python, emulador nem nenhuma dependencia extra.

----------------------------------------------------------------------
2. CONTROLES PADRAO (1000 Hz + Arcade Unificado)
----------------------------------------------------------------------
  Suporte simultaneo para Teclado Arcade, Controle Arcade HID USB
  (DAO/Gamo2/YuanCon/Sanwa) e Joysticks tradicionais (Xbox/PS/Switch):

  [Teclado Arcade - 9 Botoes]
    C  = Branco Esquerdo   (Lane 1 / Voltar nos menus)
    F  = Amarelo Esquerdo  (Lane 2 / L - Dificuldade)
    V  = Verde Esquerdo    (Lane 3 / Esquerda nos menus)
    G  = Azul Esquerdo     (Lane 4 / Cima nos menus)
    B  = Vermelho Centro   (Lane 5 / Confirmar nos menus)
    H  = Azul Direito      (Lane 6 / Baixo nos menus)
    N  = Verde Direito     (Lane 7 / Direita nos menus)
    J  = Amarelo Direito   (Lane 8 / R - Dificuldade)
    M  = Branco Direito    (Lane 9 / Triangulo / Party-Item)
    Enter = Start  |  Backspace = Select  |  Setas = Navegacao

  [Atalhos]
    ESC        = Abre/Fecha o Menu Overlay do Recomp
    Alt+Enter  = Tela Cheia Sem Borda  |  F11 = Tela Cheia
    F6         = Alterna modo Arcade (AUTO / GAMEPLAY / MENU)

----------------------------------------------------------------------
3. MENU OVERLAY (Aperte ESC a qualquer momento)
----------------------------------------------------------------------
  Controlado 100% via teclado, controle tradicional ou controle arcade:
  - Controles (Key Config): remapeie os 9 botoes no teclado ou HID USB
    com indicador visual colorido em tempo real.
  - Sincronia / Offset: ajuste independente de Audio Offset (ms) e
    Visual Offset (ms) de 1 em 1 ms (segure Shift para pular de 5 em 5).
  - Audio & Video: Volume Master (1% em 1%), Buffer WASAPI (10/16/32 ms),
    Modo de Tela e VSync.
  - Gerenciar Saves (5 Slots): crie, troque ou delete ate 5 perfis de
    save diferentes — incluindo a opcao "Full Unlock (100%)" para
    liberar todas as musicas, personagens e itens!
  - Reiniciar Jogo (Reset): reinicia limpo para a tela inicial.

----------------------------------------------------------------------
4. NOVIDADES DA BETA v0.1
----------------------------------------------------------------------
  - Free Play Mode, Party Mode (incluindo mapa da cidade e missoes),
    Battle e Training funcionando nativamente em Windows x64 + Vulkan.
  - Polling de input a 1000 Hz e audio WASAPI de baixa latencia.
  - Calibracao de sincronia base ajustada para 0 ms / 0 ms.
  - Gerenciador de 5 saves + Full Unlock (100%) integrado no Overlay.
  - Correcao automatica dos 6 mapas do Party Mode em qualquer save novo.

Bom jogo e obrigado por testar a Beta v0.1!
'''


def main() -> None:
    version = sys.argv[1] if len(sys.argv) > 1 else "v0.1"
    out_dir = ROOT / "release" / version
    tools_dir = out_dir / "tools"
    if out_dir.exists():
        shutil.rmtree(out_dir)
    tools_dir.mkdir(parents=True, exist_ok=True)

    for name in GAME_FILES:
        src = BUILD_GAME / name
        if not src.is_file():
            raise SystemExit(f"Missing build artifact: {src} (run scripts/build_popn2.py first)")
        shutil.copy2(src, out_dir / name)

    for name in TOOL_FILES:
        src = TOOLS_BIN / name
        if not src.is_file():
            raise SystemExit(f"Missing tool binary: {src}")
        shutil.copy2(src, tools_dir / name)

    (tools_dir / "extract_iso.ps1").write_text(EXTRACT_ISO_PS1, encoding="utf-8")
    (out_dir / "Setup_ISO.bat").write_text(SETUP_ISO_BAT, encoding="utf-8", newline="\r\n")
    (out_dir / "Play.bat").write_text(PLAY_BAT, encoding="utf-8", newline="\r\n")
    (out_dir / "README.txt").write_text(README_TXT, encoding="utf-8", newline="\r\n")

    total = sum(p.stat().st_size for p in out_dir.rglob("*") if p.is_file())
    print(f"[ok] Packaged BYOD release -> {out_dir} ({total / (1024*1024):.1f} MiB, zero copyrighted assets)")


if __name__ == "__main__":
    main()
