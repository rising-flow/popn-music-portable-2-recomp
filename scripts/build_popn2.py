#!/usr/bin/env python3
"""Configure and build build/game/popn2-game.exe using the 100% portable local toolchain."""

from __future__ import annotations

import os
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CMAKE = ROOT / ".venv" / "Scripts" / "cmake.exe"
NINJA = ROOT / ".venv" / "Scripts" / "ninja.exe"
MINGW = ROOT / "tools" / "llvm-mingw" / "bin"
SDL2 = ROOT / "tools" / "sdl2" / "x86_64-w64-mingw32"
VULKAN_LIB = ROOT / "tools" / "vulkan" / "libvulkan-1.a"
BUILD_DIR = ROOT / "build"
GEN_DIR = ROOT / "work" / "gen"

# Idempotent hooks applying Overlay Visual Offset (ms) ONLY to visual note/bar
# time reads (leaving the judgement clock at 0x000764C8 untouched).
VISUAL_OFFSET_HOOKS = [
    (
        "popn2_funcs_054.c",
        "    /* 0006B384  lw         $a2, 680($a1) */\n    r_a2 = psp_read32(r_a1 + 680);",
        "    /* 0006B384  lw         $a2, 680($a1) */\n    r_a2 = popn_overlay_apply_visual_offset(psp_read32(r_a1 + 680));",
    ),
    (
        "popn2_funcs_055.c",
        "    /* 0006C1B0  lw         $fp, 680($a0) */\n    r_fp = psp_read32(r_a0 + 680);",
        "    /* 0006C1B0  lw         $fp, 680($a0) */\n    r_fp = popn_overlay_apply_visual_offset(psp_read32(r_a0 + 680));",
    ),
    (
        "popn2_funcs_058.c",
        "    /* 00074494  lw         $a0, 680($a0) */\n    r_a0 = psp_read32(r_a0 + 680);",
        "    /* 00074494  lw         $a0, 680($a0) */\n    r_a0 = popn_overlay_apply_visual_offset(psp_read32(r_a0 + 680));",
    ),
]


def apply_visual_offset_hooks() -> None:
    old_decl = "extern uint32_t popn_overlay_apply_visual_offset(uint32_t song_ms);\n"
    decl = "#include <stdint.h>\n" + old_decl
    for fname, old, new in VISUAL_OFFSET_HOOKS:
        p = GEN_DIR / fname
        if not p.exists():
            continue
        text = p.read_text(encoding="utf-8")
        changed = False
        if text.startswith(old_decl):
            text = "#include <stdint.h>\n" + text
            changed = True
        if new not in text and old in text:
            text = text.replace(old, new, 1)
            changed = True
        if new in text and decl not in text:
            text = decl + text
            changed = True
        if changed:
            p.write_text(text, encoding="utf-8")
            print(f"[hook] Applied Visual Offset hook to {fname}")


def main() -> None:
    apply_visual_offset_hooks()
    jobs = str(os.cpu_count() or 8)
    subprocess.run(
        [
            str(CMAKE),
            "-S", str(ROOT),
            "-B", str(BUILD_DIR),
            "-G", "Ninja",
            "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_C_FLAGS=-DSDL_MAIN_HANDLED",
            f"-DCMAKE_MAKE_PROGRAM={NINJA.as_posix()}",
            f"-DCMAKE_C_COMPILER={(MINGW / 'x86_64-w64-mingw32-clang.exe').as_posix()}",
            f"-DCMAKE_RC_COMPILER={(MINGW / 'x86_64-w64-mingw32-windres.exe').as_posix()}",
            f"-DCMAKE_PREFIX_PATH={SDL2.as_posix()}",
            f"-DVULKAN_LIBRARY={VULKAN_LIB.as_posix()}",
        ],
        check=True,
    )
    subprocess.run([str(CMAKE), "--build", str(BUILD_DIR), "-j", jobs], check=True)
    exe = BUILD_DIR / "game" / "popn2-game.exe"
    print(f"[ok] Built {exe} ({exe.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
