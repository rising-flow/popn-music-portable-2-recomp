#!/usr/bin/env python3
"""Download and extract the 100% portable Windows x64 toolchain into tools/.

Uses the exact pinned, SHA-256 verified inputs from emotionalsense-p3's release.yml.
Nothing is installed globally or written outside this repository folder.
"""

from __future__ import annotations

import argparse
import hashlib
import shutil
import tarfile
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
DL = TOOLS / "dl"

LLVM_MINGW_VER = "20261104"
SDL2_VER = "2.30.9"
FFMPEG_TAG = "autobuild-2026-11-30-12-45"
FFMPEG_BUILD = "n8.1.3-1018-g945159fc5b"
PSPDECRYPT_REV = "c156627db7634d395c380c0a9589130f603307fc"

ARCHIVES = [
    {
        "name": "llvm-mingw",
        "filename": f"llvm-mingw-{LLVM_MINGW_VER}-ucrt-x86_64.zip",
        "url": f"https://github.com/mstorsjo/llvm-mingw/releases/download/{LLVM_MINGW_VER}/llvm-mingw-{LLVM_MINGW_VER}-ucrt-x86_64.zip",
        "sha256": "552191b5754c49a5a20723276a6fc56541ea1922c4c50b7b669022333fc1b40f",
        "dest": TOOLS / "llvm-mingw",
        "top_dir": f"llvm-mingw-{LLVM_MINGW_VER}-ucrt-x86_64",
    },
    {
        "name": "sdl2",
        "filename": f"SDL2-devel-{SDL2_VER}-mingw.tar.gz",
        "url": f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL2_VER}/SDL2-devel-{SDL2_VER}-mingw.tar.gz",
        "sha256": "b188d165dc4a0372042bff3d0c18e9bb90772581e92a7b8b47b521b47714f75c",
        "dest": TOOLS / "sdl2",
        "top_dir": f"SDL2-{SDL2_VER}",
    },
    {
        "name": "ffmpeg",
        "filename": f"ffmpeg-{FFMPEG_BUILD}-win64-lgpl-shared-8.1.zip",
        "url": f"https://github.com/BtbN/FFmpeg-Builds/releases/download/{FFMPEG_TAG}/ffmpeg-{FFMPEG_BUILD}-win64-lgpl-shared-8.1.zip",
        "sha256": "ee25bbe9f737686b2184ff119cada3f3db3371e73d9a5839c63feaee84537d4e",
        "dest": TOOLS / "ffmpeg",
        "top_dir": f"ffmpeg-{FFMPEG_BUILD}-win64-lgpl-shared-8.1",
    },
    {
        "name": "pspdecrypt-src",
        "filename": f"pspdecrypt-{PSPDECRYPT_REV[:7]}.tar.gz",
        "url": f"https://github.com/John-K/pspdecrypt/archive/{PSPDECRYPT_REV}.tar.gz",
        "sha256": None,  # GitHub archive commit-pinned
        "dest": TOOLS / "src" / "pspdecrypt",
        "top_dir": f"pspdecrypt-{PSPDECRYPT_REV}",
    },
]


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(1 << 20)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def download_all() -> None:
    DL.mkdir(parents=True, exist_ok=True)
    for item in ARCHIVES:
        dest_file = DL / item["filename"]
        if dest_file.exists():
            if item["sha256"]:
                got = sha256_file(dest_file)
                if got == item["sha256"]:
                    print(f"[ok] {item['filename']} (cached, sha256 OK)")
                    continue
                print(f"[warn] {item['filename']} sha256 mismatch, re-downloading...")
            else:
                print(f"[ok] {item['filename']} (cached)")
                continue

        print(f"[dl] {item['name']} -> {item['filename']}")
        tmp = dest_file.with_suffix(dest_file.suffix + ".part")
        req = urllib.request.Request(item["url"], headers={"User-Agent": "popn-recomp-setup/1.0"})
        with urllib.request.urlopen(req, timeout=120) as resp, open(tmp, "wb") as out:
            total = int(resp.headers.get("Content-Length") or 0)
            done = 0
            while True:
                buf = resp.read(1 << 18)
                if not buf:
                    break
                out.write(buf)
                done += len(buf)
            if total:
                print(f"     downloaded {done / (1024*1024):.1f} / {total / (1024*1024):.1f} MiB")
            else:
                print(f"     downloaded {done / (1024*1024):.1f} MiB")

        if item["sha256"]:
            got = sha256_file(tmp)
            if got != item["sha256"]:
                tmp.unlink(missing_ok=True)
                raise SystemExit(f"SHA-256 mismatch for {item['filename']}: got {got}, expected {item['sha256']}")
            print(f"     sha256 OK ({got[:12]}...)")
        tmp.replace(dest_file)


def extract_all() -> None:
    for item in ARCHIVES:
        archive = DL / item["filename"]
        dest: Path = item["dest"]
        if not archive.exists():
            raise SystemExit(f"Missing archive {archive}; run --download first")
        if dest.exists() and any(dest.iterdir()):
            print(f"[ok] {item['name']} already extracted at {dest}")
            continue

        print(f"[extract] {item['filename']} -> {dest}")
        stage = TOOLS / "_stage" / item["name"]
        if stage.exists():
            shutil.rmtree(stage)
        stage.mkdir(parents=True, exist_ok=True)

        if archive.name.endswith(".zip"):
            with zipfile.ZipFile(archive, "r") as zf:
                zf.extractall(stage)
        elif archive.name.endswith(".tar.gz"):
            with tarfile.open(archive, "r:gz") as tf:
                tf.extractall(stage, filter="data")
        else:
            raise SystemExit(f"Unsupported archive type: {archive}")

        src_root = stage / item["top_dir"]
        if not src_root.is_dir():
            # Fallback if archive root differs
            dirs = [p for p in stage.iterdir() if p.is_dir()]
            if len(dirs) == 1:
                src_root = dirs[0]
            else:
                src_root = stage

        dest.parent.mkdir(parents=True, exist_ok=True)
        if dest.exists():
            shutil.rmtree(dest)
        shutil.move(str(src_root), str(dest))
        shutil.rmtree(stage, ignore_errors=True)
        print(f"     done: {dest}")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--download", action="store_true")
    ap.add_argument("--extract", action="store_true")
    args = ap.parse_args()
    if not args.download and not args.extract:
        args.download = True
        args.extract = True
    if args.download:
        download_all()
    if args.extract:
        extract_all()


if __name__ == "__main__":
    main()
