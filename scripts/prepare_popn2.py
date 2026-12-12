#!/usr/bin/env python3
"""Passo 2 helper: extract ISO, decrypt EBOOT.BIN, relocate PRX, and emit C with allegrexrecomp."""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_ISO = ROOT / "isos" / "Pop'n Music Portable 2 (Japan).iso"
DATA_DIR = ROOT / "work" / "data"
GEN_DIR = ROOT / "work" / "gen"
TOOLS_BIN = ROOT / "tools" / "bin"

SECTOR = 2048


def read_sfo(b: bytes) -> dict:
    if b[:4] != b"\x00PSF":
        return {}
    key_tab, data_tab, n = struct.unpack_from("<III", b, 8)
    out = {}
    for i in range(n):
        ko, fmt, ln, mx, do = struct.unpack_from("<HHIII", b, 20 + i * 16)
        k = b[key_tab + ko:b.index(b"\0", key_tab + ko)].decode("utf-8", "replace")
        v = b[data_tab + do:data_tab + do + ln]
        out[k] = struct.unpack("<I", v[:4])[0] if fmt == 0x0404 else v.rstrip(b"\0").decode("utf-8", "replace")
    return out


def walk_iso(f) -> list[tuple[str, int, int, bool]]:
    f.seek(16 * SECTOR)
    pvd = f.read(SECTOR)
    if pvd[1:6] != b"CD001" or pvd[0] != 1:
        raise SystemExit("Not a valid ISO9660 image")
    root = pvd[156:156 + 34]
    root_lba = struct.unpack_from("<I", root, 2)[0]
    root_size = struct.unpack_from("<I", root, 10)[0]

    entries: list[tuple[str, int, int, bool]] = []
    seen: set[int] = set()

    def rec(lba: int, size: int, prefix: str) -> None:
        if lba in seen:
            return
        seen.add(lba)
        f.seek(lba * SECTOR)
        data = f.read(size)
        pos = 0
        while pos < len(data):
            ln = data[pos]
            if ln == 0:
                pos = (pos // SECTOR + 1) * SECTOR
                continue
            r = data[pos:pos + ln]
            pos += ln
            e_lba = struct.unpack_from("<I", r, 2)[0]
            e_size = struct.unpack_from("<I", r, 10)[0]
            flags = r[25]
            nlen = r[32]
            name = r[33:33 + nlen]
            if name in (b"\x00", b"\x01"):
                continue
            name_s = name.decode("ascii", "replace").split(";")[0]
            path = f"{prefix}{name_s}"
            is_dir = bool(flags & 2)
            entries.append((path, e_lba, e_size, is_dir))
            if is_dir:
                rec(e_lba, e_size, path + "/")

    rec(root_lba, root_size, "")
    return entries


def step_extract(iso_path: Path) -> None:
    disc_dir = DATA_DIR / "disc"
    ms_dir = DATA_DIR / "ms"
    disc_dir.mkdir(parents=True, exist_ok=True)
    ms_dir.mkdir(parents=True, exist_ok=True)

    with open(iso_path, "rb") as f:
        entries = walk_iso(f)
        files = [e for e in entries if not e[3]]
        total_bytes = sum(e[2] for e in files)

        # Save disc_lba.txt (same format psprecomp uses for umd0: sector reads)
        lba_lines = [f"{lba} {sz} {path}\n" for path, lba, sz, _ in files]
        (DATA_DIR / "disc_lba.txt").write_text("".join(lba_lines), encoding="utf-8")

        extracted = 0
        skipped = 0
        for path, lba, sz, _ in files:
            dest = disc_dir / path
            if dest.exists() and dest.stat().st_size == sz:
                skipped += 1
                continue
            dest.parent.mkdir(parents=True, exist_ok=True)
            tmp = dest.with_name(dest.name + ".part")
            f.seek(lba * SECTOR)
            left = sz
            with open(tmp, "wb") as out:
                while left > 0:
                    chunk = f.read(min(left, 8 << 20))
                    if not chunk:
                        raise SystemExit(f"Short read extracting {path}")
                    out.write(chunk)
                    left -= len(chunk)
            tmp.replace(dest)
            extracted += 1

        # Verify all files match ISO sizes
        bad = 0
        for path, _, sz, _ in files:
            dest = disc_dir / path
            if not dest.is_file() or dest.stat().st_size != sz:
                print(f"[FAIL] size mismatch: {path}")
                bad += 1
        if bad:
            raise SystemExit(f"{bad} files failed verification")

        sfo = read_sfo((disc_dir / "PSP_GAME" / "PARAM.SFO").read_bytes())
        print(f"[ok] Extracted {extracted} files ({skipped} cached), verified {len(files)}/{len(files)} files ({total_bytes / (1024*1024):.1f} MiB)")
        print(f"[ok] PARAM.SFO: {sfo.get('TITLE')} [{sfo.get('DISC_ID')}] v{sfo.get('APP_VER')} (FW {sfo.get('PSP_SYSTEM_VER')})")


def step_decrypt_and_reloc() -> None:
    eboot = DATA_DIR / "disc" / "PSP_GAME" / "SYSDIR" / "EBOOT.BIN"
    mod_dir = DATA_DIR / "module"
    mod_dir.mkdir(parents=True, exist_ok=True)
    raw_elf = mod_dir / "eboot.raw.elf"
    final_elf = mod_dir / "eboot.elf"

    pspdecrypt = TOOLS_BIN / "pspdecrypt.exe"
    prxreloc = TOOLS_BIN / "es_prxreloc.exe"

    print(f"[run] {pspdecrypt.name} -> {raw_elf.name}")
    r = subprocess.run([str(pspdecrypt), str(eboot), "-o", str(raw_elf)], capture_output=True, text=True)
    if r.stdout.strip():
        print(r.stdout.strip())
    if r.stderr.strip():
        print(r.stderr.strip())
    if r.returncode != 0 or not raw_elf.is_file():
        raise SystemExit(f"pspdecrypt failed (rc={r.returncode})")

    data = raw_elf.read_bytes()
    if data[:4] != b"\x7fELF":
        raise SystemExit(f"Decrypted output is not ELF (magic={data[:4]!r})")
    e_type = struct.unpack_from("<H", data, 16)[0]
    e_entry = struct.unpack_from("<I", data, 24)[0]
    e_phoff = struct.unpack_from("<I", data, 28)[0]
    e_shoff = struct.unpack_from("<I", data, 32)[0]
    e_phentsize = struct.unpack_from("<H", data, 42)[0]
    e_phnum = struct.unpack_from("<H", data, 44)[0]
    e_shentsize = struct.unpack_from("<H", data, 46)[0]
    e_shnum = struct.unpack_from("<H", data, 48)[0]
    sha = hashlib.sha256(data).hexdigest()

    print(f"[ok] Decrypted ELF: {len(data):,} bytes, sha256={sha[:16]}...")
    print(f"     e_type=0x{e_type:04X} ({'ET_PRX' if e_type == 0xFFA0 else 'ET_EXEC' if e_type == 2 else 'OTHER'}), entry=0x{e_entry:08X}, phnum={e_phnum}, shnum={e_shnum}")
    for i in range(e_phnum):
        p_type, p_off, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = struct.unpack_from(
            "<IIIIIIII", data, e_phoff + i * e_phentsize
        )
        print(f"     PH[{i}]: type=0x{p_type:08X} off=0x{p_off:06X} vaddr=0x{p_vaddr:08X} paddr=0x{p_paddr:08X} filesz=0x{p_filesz:06X} memsz=0x{p_memsz:06X} flags=0x{p_flags:X}")

    if e_type == 0xFFA0:
        print(f"[run] {prxreloc.name} -> {final_elf.name}")
        r2 = subprocess.run([str(prxreloc), str(raw_elf), str(final_elf)], capture_output=True, text=True)
        if r2.stdout.strip():
            print(r2.stdout.strip())
        if r2.stderr.strip():
            print(r2.stderr.strip())
        if r2.returncode != 0 or not final_elf.is_file():
            raise SystemExit(f"es_prxreloc failed (rc={r2.returncode})")
        print(f"[ok] Relocated PRX: {final_elf} ({final_elf.stat().st_size:,} bytes)")
    else:
        shutil.copy2(raw_elf, final_elf)
        print(f"[ok] Static ELF (no PRX relocation needed): copied to {final_elf}")


def step_recomp() -> None:
    elf = DATA_DIR / "module" / "eboot.elf"
    tool = TOOLS_BIN / "allegrexrecomp.exe"
    if not elf.is_file():
        raise SystemExit(f"Missing {elf}; run --decrypt first")

    print("=== allegrexrecomp info ===")
    r_info = subprocess.run([str(tool), "info", str(elf)], capture_output=True, text=True)
    print(r_info.stdout)
    if r_info.stderr:
        print(r_info.stderr)
    if r_info.returncode != 0:
        raise SystemExit(f"allegrexrecomp info failed (rc={r_info.returncode})")

    print("=== allegrexrecomp funcs ===")
    r_funcs = subprocess.run([str(tool), "funcs", str(elf)], capture_output=True, text=True)
    print(r_funcs.stdout)
    if r_funcs.stderr:
        print(r_funcs.stderr)
    if r_funcs.returncode != 0:
        raise SystemExit(f"allegrexrecomp funcs failed (rc={r_funcs.returncode})")

    print("=== allegrexrecomp emit ===")
    if GEN_DIR.exists():
        shutil.rmtree(GEN_DIR)
    GEN_DIR.mkdir(parents=True, exist_ok=True)
    r_emit = subprocess.run([str(tool), "emit", str(elf), str(GEN_DIR), "popn2"], capture_output=True, text=True)
    print(r_emit.stdout)
    if r_emit.stderr:
        print(r_emit.stderr)
    if r_emit.returncode != 0:
        raise SystemExit(f"allegrexrecomp emit failed (rc={r_emit.returncode})")

    c_files = sorted(GEN_DIR.glob("*.c"))
    h_files = sorted(GEN_DIR.glob("*.h"))
    print(f"[ok] Generated {len(c_files)} .c files and {len(h_files)} .h files in {GEN_DIR}")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--iso", type=Path, default=DEFAULT_ISO)
    ap.add_argument("--extract", action="store_true")
    ap.add_argument("--decrypt", action="store_true")
    ap.add_argument("--recomp", action="store_true")
    args = ap.parse_args()
    if not (args.extract or args.decrypt or args.recomp):
        args.extract = args.decrypt = args.recomp = True
    if args.extract:
        step_extract(args.iso)
    if args.decrypt:
        step_decrypt_and_reloc()
    if args.recomp:
        step_recomp()


if __name__ == "__main__":
    main()
