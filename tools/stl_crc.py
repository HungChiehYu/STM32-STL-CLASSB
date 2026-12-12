#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""stl_crc.py - X-CUBE-CLASSB-L4 STL Flash CRC offline calc/verify (L496RG)

Rules (UM3166 Rev 2 sec.4.1.3 / 6.2.2; CLASSB_INTEGRATION_REPORT.md sec.3):
  ROM_START=0x08000000, ROM_END=0x0807FFFF (Bank 1, 512 x 1 KB sections).
  CRC_START = ROM_END - 4*512 + 1 = 0x0807F800; CRC area 0x0807F800-0x0807FFFF.
  BL sections 0-95 -> slots 0x0807F800-0x0807F97F.
  AP sections 96-509 -> slots 0x0807F980-0x0807FFF4 (fwSize max 423424 B).
  Each section CRC covers only the part overlaying the binary/subset
  (last partial section ends at the subset end, no 0xFF padding).
  CRC32 = IEEE 802.3 (binascii.crc32), same as STL hardware CRC setup.

Validation (R-07): every invalid input is an explicit error with a
non-zero exit code - reversed/unaligned/out-of-image subsets, subsets
reaching into the CRC area, empty or oversized binaries, unaligned
base/ROM bounds. There is no vacuous PASS: verify requires at least
one section and every slot must lie inside the image.

Examples (subset end = actual binary end, NOT the CRC area end):
  # AP patched+CRC image: end = 0x08018000 + 512 + fw_size - 1.
  # fw_size is header+76; e.g. fw_size=5000 -> end 0x08019587.
  python stl_crc.py verify --bin AP_with_crc.bin --base 0x08018000 ^
      --rom-start 0x08000000 --rom-end 0x0807FFFF ^
      --subsets 0x08018000:0x08019587
  # Merged Bank 1 image (tools/merge_flash_image.py), BL end = BL code
  # end (_edata_load+3), AP end as above:
  python stl_crc.py verify --bin merged_bank1.bin --base 0x08000000 ^
      --rom-start 0x08000000 --rom-end 0x0807FFFF ^
      --subsets 0x08000000:0x08004FFF 0x08018000:0x08019587
  python stl_crc.py calc --bin synth_ap.bin --base 0x08018000 ^
      --rom-start 0x08000000 --rom-end 0x0807FFFF ^
      --out synth_crc.bin --report synth_crc.txt

On Windows use `python` (or `py -3`); on Linux `python3`. Paths may be
relative or absolute; text output is UTF-8.
"""

import argparse
import binascii
import sys
from pathlib import Path

FLASH_SECTION_SIZE = 1024


class InputError(Exception):
    pass


def parse_int(text: str, what: str) -> int:
    try:
        return int(text, 0)
    except (ValueError, TypeError):
        raise InputError(f"{what}: not a number: {text!r}")


def crc_start_addr(rom_start: int, rom_end: int) -> int:
    n = (rom_end + 1 - rom_start) // FLASH_SECTION_SIZE
    return rom_end - 4 * n + 1


def check_rom(rom_start: int, rom_end: int) -> int:
    if rom_start % FLASH_SECTION_SIZE != 0:
        raise InputError(f"rom-start 0x{rom_start:08X} not 1 KB aligned")
    if rom_end < rom_start:
        raise InputError(f"rom-end 0x{rom_end:08X} < rom-start 0x{rom_start:08X}")
    if (rom_end + 1 - rom_start) % FLASH_SECTION_SIZE != 0:
        raise InputError("ROM size is not a multiple of 1 KB sections")
    crc_start = crc_start_addr(rom_start, rom_end)
    if crc_start <= rom_start:
        raise InputError("ROM range too small: CRC area overlaps ROM start")
    return crc_start


def read_bin(path_text: str) -> bytes:
    path = Path(path_text)
    if not path.is_file():
        raise InputError(f"binary not found: {path}")
    data = path.read_bytes()
    if len(data) == 0:
        raise InputError(f"binary is empty: {path}")
    return data


def check_base(base: int, rom_start: int, crc_start: int) -> None:
    if base % FLASH_SECTION_SIZE != 0:
        raise InputError(
            f"base 0x{base:08X} not 1 KB aligned "
            "(AP image base is the header 0x08018000, not FW 0x08018200)")
    if not (rom_start <= base < crc_start):
        raise InputError(
            f"base 0x{base:08X} outside [rom-start 0x{rom_start:08X}, "
            f"CRC area 0x{crc_start:08X})")


def section_crc(data: bytes, base: int, sect_start: int, subset_end: int) -> int:
    lo = max(sect_start, base)
    hi = min(sect_start + FLASH_SECTION_SIZE - 1, subset_end)
    if hi < lo:
        raise InputError(f"section 0x{sect_start:08X} outside subset")
    return binascii.crc32(data[lo - base:hi - base + 1]) & 0xFFFFFFFF


def calc(bin_path: str, base: int, rom_start: int, rom_end: int):
    crc_start = check_rom(rom_start, rom_end)
    check_base(base, rom_start, crc_start)
    data = read_bin(bin_path)
    binary_end = base + len(data) - 1
    if binary_end >= crc_start:
        raise InputError(
            f"binary end 0x{binary_end:08X} reaches CRC area "
            f"0x{crc_start:08X} (len {len(data)} B at base 0x{base:08X}); "
            "calc input must be code/header only, without the CRC area")
    slots = []
    sect = base
    while sect <= binary_end:
        idx = (sect - rom_start) // FLASH_SECTION_SIZE
        slot_addr = crc_start + 4 * idx
        if slot_addr + 3 > rom_end:
            raise InputError(f"CRC slot 0x{slot_addr:08X} beyond rom-end")
        slots.append((slot_addr, sect, section_crc(data, base, sect, binary_end)))
        sect += FLASH_SECTION_SIZE
    if not slots:
        raise InputError("no sections to calculate")
    return data, binary_end, crc_start, slots


def cmd_calc(args) -> int:
    base = parse_int(args.base, "--base")
    rom_start = parse_int(args.rom_start, "--rom-start")
    rom_end = parse_int(args.rom_end, "--rom-end")
    data, binary_end, crc_start, slots = calc(args.bin, base, rom_start, rom_end)
    first, last = slots[0][0], slots[-1][0]
    blob = bytearray(b"\xFF" * (last - first + 4))
    lines = [
        f"bin: {args.bin}  base=0x{base:08X}  len={len(data)} bytes",
        f"binary_end (inclusive): 0x{binary_end:08X}",
        f"ROM_START=0x{rom_start:08X} ROM_END=0x{rom_end:08X}",
        f"CRC_START=0x{crc_start:08X}  slots: 0x{first:08X}-0x{last + 3:08X} "
        f"({len(slots)} sections, {len(blob)} bytes)",
        "",
        "section_start  slot_addr    crc32",
    ]
    for slot_addr, sect, crc in slots:
        blob[slot_addr - first:slot_addr - first + 4] = crc.to_bytes(4, "little")
        lines.append(f"0x{sect:08X}     0x{slot_addr:08X}  0x{crc:08X}")
    Path(args.out).write_bytes(bytes(blob))
    Path(args.report).write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("\n".join(lines))
    print(f"\nblob written: {args.out} ({len(blob)} bytes, first slot 0x{first:08X})")
    return 0


def parse_subsets(specs, base, image_end, rom_start, crc_start):
    if not specs:
        raise InputError("at least one --subsets range is required")
    subsets = []
    seen_sections = set()
    for spec in specs:
        parts = spec.split(":")
        if len(parts) != 2:
            raise InputError(f"subset {spec!r}: expected start:end")
        start = parse_int(parts[0], f"subset {spec!r} start")
        end = parse_int(parts[1], f"subset {spec!r} end")
        if start > end:
            raise InputError(
                f"subset {spec!r}: start 0x{start:08X} > end 0x{end:08X} (reversed)")
        if start % FLASH_SECTION_SIZE != 0:
            raise InputError(f"subset {spec!r}: start not 1 KB aligned")
        if start < rom_start:
            raise InputError(f"subset {spec!r}: start below rom-start")
        if end >= crc_start:
            raise InputError(
                f"subset {spec!r}: end 0x{end:08X} reaches CRC area "
                f"0x{crc_start:08X}; subset end must be the actual binary "
                "end (e.g. _edata_load+3 or header+512+fw_size-1)")
        if start < base or end > image_end:
            raise InputError(
                f"subset {spec!r} outside image "
                f"[0x{base:08X}, 0x{image_end:08X}]")
        sect = start
        while sect <= end:
            if sect in seen_sections:
                raise InputError(f"section 0x{sect:08X} covered by two subsets")
            seen_sections.add(sect)
            sect += FLASH_SECTION_SIZE
        subsets.append((start, end))
    if not seen_sections:
        raise InputError("subsets cover no sections")
    return subsets


def cmd_verify(args) -> int:
    base = parse_int(args.base, "--base")
    rom_start = parse_int(args.rom_start, "--rom-start")
    rom_end = parse_int(args.rom_end, "--rom-end")
    crc_start = check_rom(rom_start, rom_end)
    check_base(base, rom_start, crc_start)
    data = read_bin(args.bin)
    image_end = base + len(data) - 1
    subsets = parse_subsets(args.subsets, base, image_end, rom_start, crc_start)
    ok = True
    checked = 0
    for sub_start, sub_end in subsets:
        sect = sub_start
        while sect <= sub_end:
            idx = (sect - rom_start) // FLASH_SECTION_SIZE
            slot_addr = crc_start + 4 * idx
            off = slot_addr - base
            if off < 0 or off + 4 > len(data):
                raise InputError(
                    f"CRC slot 0x{slot_addr:08X} for section 0x{sect:08X} "
                    f"outside image [0x{base:08X}, 0x{image_end:08X}]; "
                    "verify input must include the CRC area")
            stored = int.from_bytes(data[off:off + 4], "little")
            expected = section_crc(data, base, sect, sub_end)
            flag = "OK  " if stored == expected else "FAIL"
            if stored != expected:
                ok = False
            checked += 1
            print(f"{flag} section 0x{sect:08X} slot 0x{slot_addr:08X} "
                  f"stored=0x{stored:08X} expected=0x{expected:08X}")
            sect += FLASH_SECTION_SIZE
    if checked == 0:
        raise InputError("no sections checked")
    print(f"VERIFY {'PASS' if ok else 'FAIL'} ({checked} sections)")
    return 0 if ok else 1


def main() -> int:
    ap = argparse.ArgumentParser(description="STL Flash CRC calculator/verifier (UM3166)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("calc", help="compute CRC blob for a binary (no CRC area inside)")
    c.add_argument("--bin", required=True)
    c.add_argument("--base", required=True, help="binary base, 1 KB aligned, e.g. 0x08018000")
    c.add_argument("--rom-start", required=True)
    c.add_argument("--rom-end", required=True)
    c.add_argument("--out", required=True, help="CRC blob output (.bin)")
    c.add_argument("--report", required=True, help="human-readable report (.txt)")
    c.set_defaults(func=cmd_calc)
    v = sub.add_parser("verify", help="verify CRC slots inside a full image (with CRC area)")
    v.add_argument("--bin", required=True)
    v.add_argument("--base", required=True)
    v.add_argument("--rom-start", required=True)
    v.add_argument("--rom-end", required=True)
    v.add_argument("--subsets", required=True, nargs="+",
                   help="subset ranges start:end, end = actual binary end")
    v.set_defaults(func=cmd_verify)
    args = ap.parse_args()
    try:
        return args.func(args)
    except InputError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2
    except OSError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
