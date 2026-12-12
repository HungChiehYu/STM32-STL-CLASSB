#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""check_cubemx_regen.py - post-CubeMX-regeneration guard (R-13)

CubeMX regeneration can silently drop settings that live outside its
model: .cproject defines/sourceEntries/post-build, custom linker
scripts, STL includes outside USER CODE. Run this after EVERY
regeneration (and in CI); any FAIL exits non-zero - do not commit or
build a release until all checks pass or the change is reviewed.

Usage: python tools/check_cubemx_regen.py [--root L496RG_ClassB]
Default root is the parent directory of tools/.
Checks are textual/XML only; they do not build and do not prove the
firmware works on hardware.
"""
import argparse
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

FAILURES = []


def check(ok, label, detail=""):
    print(f"{'OK  ' if ok else 'FAIL'} {label}" + (f" - {detail}" if detail and not ok else ""))
    if not ok:
        FAILURES.append(label)


def read(path):
    return path.read_text(encoding="utf-8", errors="replace") if path.is_file() else ""


def check_cproject(root, proj, postbuild_needles, defines):
    path = root / proj / ".cproject"
    check(path.is_file(), f"{proj}/.cproject exists")
    if not path.is_file():
        return
    try:
        tree = ET.parse(path)
    except ET.ParseError as exc:
        check(False, f"{proj}/.cproject is valid XML", str(exc))
        return
    configs = [e for e in tree.iter("configuration") if e.get("name") in ("Debug", "Release")]
    check(len(configs) == 2, f"{proj} has Debug+Release configurations",
          f"found {[c.get('name') for c in configs]}")
    for cfg in configs:
        name = cfg.get("name")
        post = cfg.get("postbuildStep") or ""
        for needle in postbuild_needles:
            check(needle in post, f"{proj} {name} post-build contains {needle!r}",
                  f"postbuildStep={post!r}")
        check("0x0807FFFF" not in post,
              f"{proj} {name} post-build has no invalid -sl end 0x0807FFFF")
        entries = [e.get("name") for e in cfg.iter("entry")
                   if e.get("kind") == "sourcePath"]
        for entry in ("Core", "Drivers", "Middlewares"):
            check(entry in entries, f"{proj} {name} sourceEntries has {entry}",
                  f"entries={entries}")
        values = [e.get("value") for e in cfg.iter("listOptionValue")]
        for define in defines:
            check(define in values, f"{proj} {name} define {define}")
        check(any("STM32_Safety_STL/Inc" in (v or "") for v in values),
              f"{proj} {name} STL include path")
        check(any("STM32_Safety_STL/Lib" in (v or "") for v in values),
              f"{proj} {name} STL lib path")
        check("STM32L496RGTX_FLASH.ld" in ET.tostring(cfg, encoding="unicode"),
              f"{proj} {name} uses FLASH linker script (not RAM.ld)")


def main():
    ap = argparse.ArgumentParser(description="Check settings CubeMX regeneration may drop")
    ap.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = ap.parse_args()
    root = Path(args.root)
    check((root / "BL").is_dir() and (root / "AP").is_dir(), "project root layout", str(root))

    check_cproject(root, "BL", ["postbuild_bl.ps1"], ["USE_HAL_DRIVER", "STM32L496xx"])
    check_cproject(root, "AP", ["postbuild_ap.ps1"],
                   ["USE_HAL_DRIVER", "STM32L496xx",
                    "USER_VECT_TAB_ADDRESS", "VECT_TAB_OFFSET=0x18200"])

    for proj in ("BL", "AP"):
        ld = read(root / proj / "STM32L496RGTX_FLASH.ld")
        check("backup_buffer_section" in ld, f"{proj} linker backup_buffer_section")
        check(".noinit_bms_sram" in ld, f"{proj} linker .noinit_bms_sram")
        check("ASSERT" in ld and "256" in ld, f"{proj} linker noinit ASSERT")
        ram_ld = read(root / proj / "STM32L496RGTX_RAM.ld")
        check("DO NOT USE FOR DELIVERY" in ram_ld,
              f"{proj} RAM.ld carries do-not-use warning")

    ap_ld = read(root / "AP" / "STM32L496RGTX_FLASH.ld")
    check(".fw_header" in ap_ld and "KEEP(*(.HeaderInfo))" in ap_ld,
          "AP linker .fw_header KEEP(.HeaderInfo)")
    check("ORIGIN = 0x08018000" in ap_ld and "LENGTH = 512" in ap_ld,
          "AP linker HDRINFO 512 B at 0x08018000")
    check((root / "AP/Core/Src/app_header.c").is_file(), "AP app_header.c exists")
    check((root / "AP/Core/Inc/app_header.h").is_file(), "AP app_header.h exists")

    for tool in ("patch_ap_header.ps1", "postbuild_ap.ps1", "postbuild_bl.ps1",
                 "stl_crc.py", "merge_flash_image.py"):
        check((root / "tools" / tool).is_file(), f"tools/{tool} exists")

    # .ioc known inconsistencies (R-13): report, never auto-fix the model.
    for proj in ("BL", "AP"):
        ioc = read(root / proj / f"{proj}.ioc")
        check(bool(ioc), f"{proj}/{proj}.ioc exists")
        if "MxCube.Version=" in ioc:
            ver = [ln for ln in ioc.splitlines() if ln.startswith("MxCube.Version=")][0]
            print(f"INFO {proj} .ioc {ver} (toolchain pinning: WINDOWS_BUILD_GUIDE.md)")
    print("INFO .ioc does not model: Middlewares sourceEntries, STL lib, "
          "post-build, custom linker, VECT_TAB defines - regeneration "
          "must be followed by this script (see WINDOWS_BUILD_GUIDE.md).")

    if FAILURES:
        print(f"\nCHECK FAIL ({len(FAILURES)}): " + "; ".join(FAILURES))
        return 1
    print("\nCHECK PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
