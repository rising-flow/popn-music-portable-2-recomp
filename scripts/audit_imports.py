#!/usr/bin/env python3
"""Cross-reference every NID imported by Pop'n Music Portable 2 against psprecomp and hle_djmax.c."""

from __future__ import annotations

import hashlib
import re
import struct
from collections import defaultdict
from pathlib import Path

KNOWN_NAMES = [
    # IoFileMgrForUser
    "sceIoIoctlAsync", "sceIoWaitAsync", "sceIoWaitAsyncCB", "sceIoCancel", "sceIoGetstat",
    "sceIoChstat", "sceIoLseek32Async", "sceIoReadAsync", "sceIoWriteAsync", "sceIoOpenAsync",
    "sceIoCloseAsync", "sceIoPollAsync", "sceIoSetAsyncCallback", "sceIoGetAsyncStat", "sceIoSync",
    # Kernel_Library
    "sceKernelLockLwMutex", "sceKernelUnlockLwMutex", "sceKernelTryLockLwMutex", "sceKernelLockLwMutexCB",
    "sceKernelReferLwMutexStatus",
    # LoadExecForUser
    "sceKernelLoadExec", "sceKernelExitGame", "sceKernelRegisterExitCallback",
    # ThreadManForUser
    "sceKernelCreateLwMutex", "sceKernelDeleteLwMutex", "sceKernelReferLwMutexStatusByID",
    "sceKernelCreateFpl", "sceKernelDeleteFpl", "sceKernelAllocateFpl", "sceKernelAllocateFplCB",
    "sceKernelTryAllocateFpl", "sceKernelFreeFpl", "sceKernelCancelFpl", "sceKernelReferFplStatus",
    "sceKernelCreateVpl", "sceKernelDeleteVpl", "sceKernelAllocateVpl", "sceKernelFreeVpl",
    "sceKernelCreateMbx", "sceKernelDeleteMbx", "sceKernelSendMbx", "sceKernelReceiveMbx",
    "sceKernelCreateMsgPipe", "sceKernelDeleteMsgPipe", "sceKernelSendMsgPipe", "sceKernelReceiveMsgPipe",
    "sceKernelSetAlarm", "sceKernelCancelAlarm", "sceKernelSetVTimerHandler", "sceKernelCreateVTimer",
    "sceKernelStartVTimer", "sceKernelStopVTimer", "sceKernelGetVTimerTime", "sceKernelGetVTimerTimeWide",
    "sceKernelGetThreadmanIdList", "sceKernelReferThreadStatus", "sceKernelReferEventFlagStatus",
    # UtilsForUser
    "sceKernelDcacheWritebackRange", "sceKernelDcacheWritebackInvalidateRange",
    "sceKernelDcacheInvalidateRange", "sceKernelIcacheInvalidateAll", "sceKernelIcacheInvalidateRange",
    # sceDisplay
    "sceDisplayWaitVblankStart", "sceDisplayWaitVblankStartCB", "sceDisplayGetVcount",
    "sceDisplayWaitVblank", "sceDisplayWaitVblankCB", "sceDisplayGetCurrentHcount",
    "sceDisplayGetAccumulatedHcount", "sceDisplayGetFrameBuf", "sceDisplayIsForeground",
    # sceLibFont
    "sceFontNewLib", "sceFontDoneLib", "sceFontOpen", "sceFontOpenUserFile", "sceFontOpenUserMemory",
    "sceFontClose", "sceFontGetNumFontList", "sceFontGetFontList", "sceFontFindOptimumFont",
    "sceFontFindFont", "sceFontGetFontInfo", "sceFontGetFontInfoByIndexNumber",
    "sceFontGetCharInfo", "sceFontGetCharImageRect", "sceFontGetCharGlyphImage",
    "sceFontGetCharGlyphImage_Clip", "sceFontPixelToPointH", "sceFontPixelToPointV",
    "sceFontPointToPixelH", "sceFontPointToPixelV", "sceFontSetResolution", "sceFontFlush",
    "sceFontSetAltCharacterCode", "sceFontCalcMemorySize",
    # scePspNpDrm_user
    "sceNpDrmSetLicenseeKey", "sceNpDrmClearLicenseeKey", "sceNpDrmRenameCheck",
    "sceNpDrmEdataSetupKey", "sceNpDrmEdataGetDataSize", "sceNpDrmOpen",
    # sceRtc
    "sceRtcGetTick", "sceRtcSetTick", "sceRtcGetCurrentTick", "sceRtcGetTickResolution",
    "sceRtcCompareTick", "sceRtcTickAddTicks", "sceRtcConvertUtcToLocalTime", "sceRtcConvertLocalTimeToUtc",
    "sceRtcFormatRFC2822", "sceRtcFormatRFC3339",
    # sceUtility
    "sceUtilityOskInitStart", "sceUtilityOskShutdownStart", "sceUtilityOskUpdate", "sceUtilityOskGetStatus",
    "sceUtilityNetconfInitStart", "sceUtilityNetconfShutdownStart", "sceUtilityNetconfUpdate", "sceUtilityNetconfGetStatus",
    "sceUtilityGameSharingInitStart", "sceUtilityGameSharingShutdownStart", "sceUtilityGameSharingUpdate", "sceUtilityGameSharingGetStatus",
    "sceUtilityLoadModule", "sceUtilityUnloadModule", "sceUtilityLoadAvModule", "sceUtilityUnloadAvModule",
    "sceUtilityLoadNetModule", "sceUtilityUnloadNetModule", "sceUtilityMsgDialogAbort",
    "sceUtilityGetSystemParamString", "sceUtilityLoadUsbModule", "sceUtilityUnloadUsbModule",
    "sceUtilityHtmlViewerInitStart", "sceUtilitySavedataInitStart", "sceUtilitySavedataUpdate",
    # sceWlanDrv
    "sceWlanGetSwitchState", "sceWlanDevIsPowerOn", "sceWlanGetEtherAddr",
]

NID_LOOKUP = {struct.unpack("<I", hashlib.sha1(n.encode()).digest()[:4])[0]: n for n in KNOWN_NAMES}

ROOT = Path(__file__).resolve().parent.parent
IMPORTS_C = ROOT / "work" / "gen" / "popn2_imports.c"
PSPRECOMP_HLE = ROOT / "refs" / "psprecomp" / "src" / "hle"
DJMAX_HLE = ROOT / "refs" / "emotionalsense-p3" / "game" / "hle_djmax.c"


def parse_registered(paths: list[Path]) -> dict[int, tuple[str, str, str]]:
    """Return nid -> (lib, name, source_file)."""
    out: dict[int, tuple[str, str, str]] = {}
    pat = re.compile(r'psp_hle_register\(\s*0x([0-9A-Fa-f]+)[uU]?\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"')
    for p in paths:
        txt = p.read_text(encoding="utf-8", errors="replace")
        for m in pat.finditer(txt):
            nid = int(m.group(1), 16)
            out[nid] = (m.group(2), m.group(3), p.name)
    return out


def parse_imports(path: Path) -> list[tuple[int, str, int]]:
    """Return list of (stub_addr, lib_name, nid)."""
    txt = path.read_text(encoding="utf-8", errors="replace")
    pat = re.compile(
        r'/\*\s*([^\s*]+)\s*::\s*NID\s*0x([0-9A-Fa-f]+)\s*\*/\s*'
        r'void\s+psp_import_([0-9A-Fa-f]{8})\s*\(void\)'
    )
    out = []
    for m in pat.finditer(txt):
        out.append((int(m.group(3), 16), m.group(1), int(m.group(2), 16)))
    return out


def main() -> None:
    if not IMPORTS_C.is_file():
        raise SystemExit(f"Missing {IMPORTS_C}")

    core_map = parse_registered(sorted(PSPRECOMP_HLE.glob("*.c")))
    djmax_map = parse_registered([DJMAX_HLE]) if DJMAX_HLE.is_file() else {}

    # Also read first 40 lines of popn2_imports.c to verify format if empty
    imports = parse_imports(IMPORTS_C)
    if not imports:
        print("Could not parse popn2_imports.c; first 30 lines:")
        print("\n".join(IMPORTS_C.read_text().splitlines()[:30]))
        raise SystemExit(1)

    in_core = []
    in_djmax = []
    missing = []

    by_lib = defaultdict(lambda: {"core": [], "djmax": [], "missing": []})

    seen_nids = set()
    for addr, lib, nid in imports:
        if nid in seen_nids:
            continue
        seen_nids.add(nid)
        if nid in core_map:
            c_lib, c_name, c_file = core_map[nid]
            in_core.append((c_lib, nid, c_name, c_file))
            by_lib[c_lib]["core"].append((nid, c_name))
        elif nid in djmax_map:
            d_lib, d_name, d_file = djmax_map[nid]
            in_djmax.append((d_lib, nid, d_name, d_file))
            by_lib[d_lib]["djmax"].append((nid, d_name))
        else:
            missing.append((lib, nid, addr))
            by_lib[lib]["missing"].append((nid, addr))

    total = len(seen_nids)
    print(f"=== Pop'n Music Portable 2 Firmware Import Audit ===")
    print(f"Total distinct NIDs:     {total}")
    print(f"  [OK] In psprecomp:     {len(in_core):3d} ({100*len(in_core)/total:.1f}%)")
    print(f"  [REF] In hle_djmax.c:  {len(in_djmax):3d} ({100*len(in_djmax)/total:.1f}%)")
    print(f"  [NEW] Not yet impl:    {len(missing):3d} ({100*len(missing)/total:.1f}%)")

    print("\n=== Breakdown by Library ===")
    for lib in sorted(by_lib):
        d = by_lib[lib]
        c, dj, ms = len(d["core"]), len(d["djmax"]), len(d["missing"])
        print(f"  {lib:22s}: total={c+dj+ms:2d}  core={c:2d}  djmax_ref={dj:2d}  missing={ms:2d}")

    print("\n=== Missing NIDs (not in psprecomp or hle_djmax.c) ===")
    for lib, nid, addr in sorted(missing):
        nm = NID_LOOKUP.get(nid, "?")
        print(f"  {lib:22s} 0x{nid:08X}  {nm:36s} (stub 0x{addr:08X})")


if __name__ == "__main__":
    main()
