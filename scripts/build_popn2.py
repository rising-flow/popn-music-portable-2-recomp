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


def main() -> None:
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
