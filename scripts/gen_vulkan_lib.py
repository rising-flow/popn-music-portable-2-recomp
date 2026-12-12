#!/usr/bin/env python3
"""Generate tools/vulkan/libvulkan-1.a from psprecomp's vk_mini.h and vk_wsi.h.

Avoids installing the Vulkan SDK globally; at runtime Windows loads the system
GPU driver's vulkan-1.dll.
"""

from __future__ import annotations

import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEADERS = [
    ROOT / "refs" / "psprecomp" / "src" / "vk_mini.h",
    ROOT / "refs" / "psprecomp" / "src" / "vk_wsi.h",
]
OUT_DIR = ROOT / "tools" / "vulkan"
DLLTOOL = ROOT / "tools" / "llvm-mingw" / "bin" / "llvm-dlltool.exe"


def main() -> None:
    symbols: set[str] = set()
    pat = re.compile(r"VKAPI_CALL\s+(vk[A-Za-z0-9_]+)")
    for hdr in HEADERS:
        if not hdr.is_file():
            raise SystemExit(f"Missing header: {hdr}")
        txt = hdr.read_text(encoding="utf-8", errors="replace")
        symbols.update(pat.findall(txt))

    if not symbols:
        raise SystemExit("No Vulkan symbols found in headers")

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    def_path = OUT_DIR / "vulkan-1.def"
    lib_path = OUT_DIR / "libvulkan-1.a"
    lines = ["LIBRARY vulkan-1.dll", "EXPORTS", *sorted(symbols)]
    def_path.write_text("\n".join(lines) + "\n", encoding="utf-8")

    subprocess.run(
        [str(DLLTOOL), "-m", "i386:x86-64", "-d", str(def_path), "-l", str(lib_path)],
        check=True,
    )
    print(f"[ok] Generated {lib_path} ({len(symbols)} Vulkan symbols)")


if __name__ == "__main__":
    main()
