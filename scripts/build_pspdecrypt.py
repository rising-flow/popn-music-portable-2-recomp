#!/usr/bin/env python3
"""Build tools/bin/pspdecrypt.exe using portable llvm-mingw + MSYS2 UCRT64 zlib/openssl archives.

Nothing is installed globally on Windows.
  --download : fetch zlib + openssl .pkg.tar.zst archives into tools/dl/
  --build    : extract archives, patch pspdecrypt, compile tools/bin/pspdecrypt.exe (runs offline)
"""

from __future__ import annotations

import argparse
import compression.zstd as zstd
import io
import re
import shutil
import subprocess
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
DL = TOOLS / "dl"
DEPS = TOOLS / "deps" / "pspdecrypt-ucrt64"
SRC = TOOLS / "src" / "pspdecrypt"
OUT_BIN = TOOLS / "bin" / "pspdecrypt.exe"
MINGW_BIN = TOOLS / "llvm-mingw" / "bin"

REPO_URL = "https://repo.msys2.org/mingw/ucrt64/"
PKGS = [
    ("zlib", re.compile(r'href="(mingw-w64-ucrt-x86_64-zlib-[0-9][^"]+\.pkg\.tar\.zst)"')),
    ("openssl", re.compile(r'href="(mingw-w64-ucrt-x86_64-openssl-[0-9][^"]+\.pkg\.tar\.zst)"')),
]


def download_deps() -> None:
    DL.mkdir(parents=True, exist_ok=True)
    # Check if already cached
    missing = []
    for name, pat in PKGS:
        existing = sorted(DL.glob(f"mingw-w64-ucrt-x86_64-{name}-*.pkg.tar.zst"))
        if existing:
            print(f"[ok] {existing[-1].name} (cached)")
        else:
            missing.append((name, pat))
    if not missing:
        return

    print(f"[dl] Fetching MSYS2 UCRT64 package index...")
    req = urllib.request.Request(REPO_URL, headers={"User-Agent": "popn-recomp-setup/1.0"})
    html = urllib.request.urlopen(req, timeout=60).read().decode("utf-8", "replace")

    for name, pat in missing:
        matches = pat.findall(html)
        if not matches:
            raise SystemExit(f"Could not find {name} package in {REPO_URL}")
        fname = matches[-1]
        dest = DL / fname
        tmp = dest.with_suffix(dest.suffix + ".part")
        print(f"[dl] {fname}")
        req2 = urllib.request.Request(REPO_URL + fname, headers={"User-Agent": "popn-recomp-setup/1.0"})
        with urllib.request.urlopen(req2, timeout=120) as resp, open(tmp, "wb") as out:
            shutil.copyfileobj(resp, out)
        tmp.replace(dest)
        print(f"     saved ({dest.stat().st_size / (1024*1024):.1f} MiB)")


def extract_deps() -> None:
    marker = DEPS / ".extracted"
    if marker.exists():
        print(f"[ok] pspdecrypt deps already extracted at {DEPS}")
        return
    if DEPS.exists():
        shutil.rmtree(DEPS)
    DEPS.mkdir(parents=True, exist_ok=True)

    for name, _ in PKGS:
        archives = sorted(DL.glob(f"mingw-w64-ucrt-x86_64-{name}-*.pkg.tar.zst"))
        if not archives:
            raise SystemExit(f"Missing {name} archive in {DL}; run --download first")
        arc = archives[-1]
        print(f"[extract] {arc.name}")
        raw = zstd.decompress(arc.read_bytes())
        with tarfile.open(fileobj=io.BytesIO(raw), mode="r:") as tf:
            for member in tf.getmembers():
                # Only extract headers and static/import libs under ucrt64/
                if member.name.startswith(("ucrt64/include/", "ucrt64/lib/")):
                    tf.extract(member, DEPS, filter="data")
    marker.write_text("ok\n", encoding="utf-8")


def apply_pboot_patch() -> None:
    cpp = SRC / "PrxDecrypter.cpp"
    txt = cpp.read_text(encoding="utf-8")
    if "xor_2E5E10F0" in txt:
        print("[ok] pboot-seed patch already applied")
        return
    old_key = "static const u8 key_D91681F0[] = {0x52, 0xB6, 0x36, 0x6C, 0x8C, 0x46, 0x7F, 0x7A, 0xCC, 0x11, 0x62, 0x99, 0xC1, 0x99, 0xBE, 0x98};"
    new_key = old_key + "\nstatic const u8 xor_2E5E10F0[] = {0x69, 0xBA, 0x55, 0x34, 0xF0, 0xC0, 0xD6, 0x71, 0xE3, 0x1F, 0xDB, 0x97, 0xE0, 0x7C, 0xD2, 0x2A};"
    old_ent = "\t{ 0x2E5E10F0, key_2E5E10F0, 0x48 },"
    new_ent = "\t{ 0x2E5E10F0, key_2E5E10F0, 0x48, 5, xor_2E5E10F0 },"
    if old_key not in txt or old_ent not in txt:
        raise SystemExit("Unexpected PrxDecrypter.cpp content when applying patch")
    txt = txt.replace(old_key, new_key, 1).replace(old_ent, new_ent, 1)
    cpp.write_text(txt, encoding="utf-8")
    print("[ok] Applied pspdecrypt-pboot-seed.patch")


def build_pspdecrypt() -> None:
    extract_deps()
    apply_pboot_patch()

    cc = str(MINGW_BIN / "x86_64-w64-mingw32-clang.exe")
    cxx = str(MINGW_BIN / "x86_64-w64-mingw32-clang++.exe")
    inc = str(DEPS / "ucrt64" / "include")
    lib = str(DEPS / "ucrt64" / "lib")

    obj_dir = TOOLS / "build-pspdecrypt"
    obj_dir.mkdir(parents=True, exist_ok=True)
    OUT_BIN.parent.mkdir(parents=True, exist_ok=True)

    c_srcs = [
        SRC / "libLZR.c",
        SRC / "kl4e.c",
        SRC / "syscon_ipl_keys.c",
        *sorted((SRC / "libkirk").glob("*.c")),
    ]
    cpp_srcs = [
        SRC / "common.cpp",
        SRC / "ipl_decrypt.cpp",
        SRC / "pspdecrypt_lib.cpp",
        SRC / "PrxDecrypter.cpp",
        SRC / "pspdecrypt.cpp",
        SRC / "PsarDecrypter.cpp",
    ]

    objs = []
    for s in c_srcs:
        o = obj_dir / (s.stem + ".o")
        subprocess.run([cc, "-O3", f"-I{inc}", "-c", str(s), "-o", str(o)], check=True)
        objs.append(str(o))
    for s in cpp_srcs:
        o = obj_dir / (s.stem + ".o")
        subprocess.run([cxx, "-O3", f"-I{inc}", "-c", str(s), "-o", str(o)], check=True)
        objs.append(str(o))

    subprocess.run(
        [
            cxx,
            "-O3",
            "-static",
            "-o",
            str(OUT_BIN),
            *objs,
            f"-L{lib}",
            "-lz",
            "-lcrypto",
            "-lws2_32",
            "-lcrypt32",
            "-lbcrypt",
        ],
        check=True,
    )
    print(f"[ok] Built {OUT_BIN} ({OUT_BIN.stat().st_size:,} bytes)")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--download", action="store_true")
    ap.add_argument("--build", action="store_true")
    args = ap.parse_args()
    if not args.download and not args.build:
        args.download = True
        args.build = True
    if args.download:
        download_deps()
    if args.build:
        build_pspdecrypt()


if __name__ == "__main__":
    main()
