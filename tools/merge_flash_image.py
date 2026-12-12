#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""merge_flash_image.py - single Bank 1 flash image (R-14)

Why: BL CRC slot 0x0807F800-0x0807F97F and AP CRC slot 0x0807F980-
0x0807FFFF share the same 2 KB Flash page. Flashing BL and AP as two
separate programmer operations risks the second operation erasing
that page and wiping the first slot (inference from page-erase
granularity; NOT yet measured on hardware - see WINDOWS_BUILD_GUIDE.md).
This tool merges both into one 512 KB image for a single flash
operation at 0x08000000, then verifies both STL CRC subsets.

Inputs (post-build outputs, see tools/BUILD_ORDER.md):
  --bl-elf   BL ELF after CubeProgrammer -sl (contains BL code + CRC
             section). PT_LOAD segments are placed at their LMA.
  --ap-bin   AP *_with_crc.bin after patch + -sl (base 0x08018000,
             extends to 0x0807FFFF including the CRC area).
Output:
  --out      merged_bank1.bin, base 0x08000000, 0x80000 bytes, gaps 0xFF.

Overlap rule: where BL and AP images overlap (the CRC page), bytes
must agree or one side must be 0xFF (erased); the non-0xFF byte wins.
Two different non-0xFF bytes are a hard error. AP header MAGIC,
fw_size bounds and both CRC subsets are verified; any failure exits
non-zero and no output is written. sig_algo/SHA256 fields are
unused (zero) in this STL-only phase and are not checked.
"""
import argparse
import binascii
import struct
import sys
from pathlib import Path

BANK1_BASE = 0x08000000
BANK1_SIZE = 0x80000
CRC_START = 0x0807F800
AP_HEADER = 0x08018000
AP_FW_START = 0x08018200
AP_FW_MAX = 423424


class InputError(Exception):
    pass


def read_file(path_text, what):
    path = Path(path_text)
    if not path.is_file():
        raise InputError(f"{what} not found: {path}")
    data = path.read_bytes()
    if not data:
        raise InputError(f"{what} is empty: {path}")
    return data


def elf_load_segments(data, what):
    if len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise InputError(f"{what}: not an ELF32 little-endian file")
    phoff = struct.unpack_from("<I", data, 28)[0]
    phentsize = struct.unpack_from("<H", data, 42)[0]
    phnum = struct.unpack_from("<H", data, 44)[0]
    if phentsize != 32 or phnum == 0:
        raise InputError(f"{what}: unexpected program header table")
    segments = []
    for i in range(phnum):
        off = phoff + i * 32
        if off + 32 > len(data):
            raise InputError(f"{what}: program header out of file")
        p_type, p_off, _vaddr, p_paddr, p_filesz = struct.unpack_from(
            "<IIIII", data, off)
        if p_type != 1 or p_filesz == 0:
            continue
        if p_off + p_filesz > len(data):
            raise InputError(f"{what}: PT_LOAD segment out of file")
        segments.append((p_paddr, data[p_off:p_off + p_filesz]))
    if not segments:
        raise InputError(f"{what}: no PT_LOAD segments")
    return segments


def place(image, addr, blob, what):
    start = addr - BANK1_BASE
    if start < 0 or start + len(blob) > BANK1_SIZE:
        raise InputError(
            f"{what}: [0x{addr:08X}, +{len(blob)}) outside Bank 1")
    for i, byte in enumerate(blob):
        cur = image[start + i]
        if cur == 0xFF or cur == byte:
            image[start + i] = byte
        elif byte != 0xFF:
            raise InputError(
                f"overlap conflict at 0x{addr + i:08X}: "
                f"existing 0x{cur:02X} vs {what} 0x{byte:02X}")


def verify_subset(image, start, end, name):
    checked = 0
    sect = start
    while sect <= end:
        slot = CRC_START + 4 * ((sect - BANK1_BASE) // 1024)
        stored = int.from_bytes(
            image[slot - BANK1_BASE:slot - BANK1_BASE + 4], "little")
        hi = min(sect + 1023, end)
        expected = binascii.crc32(
            image[sect - BANK1_BASE:hi - BANK1_BASE + 1]) & 0xFFFFFFFF
        if stored != expected:
            raise InputError(
                f"{name} CRC mismatch section 0x{sect:08X} slot "
                f"0x{slot:08X} stored=0x{stored:08X} expected=0x{expected:08X}")
        checked += 1
        sect += 1024
    return checked


def main():
    ap = argparse.ArgumentParser(description="Merge BL ELF + AP with-CRC bin into one Bank 1 image")
    ap.add_argument("--bl-elf", required=True, help="BL ELF after -sl")
    ap.add_argument("--ap-bin", required=True, help="AP *_with_crc.bin (base 0x08018000)")
    ap.add_argument("--out", required=True, help="merged output .bin (flash at 0x08000000)")
    args = ap.parse_args()
    try:
        bl_segments = elf_load_segments(read_file(args.bl_elf, "BL ELF"), "BL ELF")
        ap_bin = read_file(args.ap_bin, "AP bin")
        if len(ap_bin) != 0x08080000 - AP_HEADER:
            raise InputError(
                f"AP bin size {len(ap_bin)} != {0x08080000 - AP_HEADER} "
                "(expected patch + -sl output extending to 0x0807FFFF)")
        header = ap_bin[:512]
        magic = struct.unpack_from("<I", header, 64)[0]
        if magic != 0x41505048:
            raise InputError(f"AP header MAGIC 0x{magic:08X} != APPH (unpatched?)")
        fw_size = struct.unpack_from("<I", header, 76)[0]
        if fw_size == 0 or fw_size > AP_FW_MAX or fw_size % 4 != 0:
            raise InputError(f"AP fw_size {fw_size} invalid (0, >{AP_FW_MAX} or not x4)")
        fw_start = struct.unpack_from("<I", header, 80)[0]
        if fw_start != AP_FW_START:
            raise InputError(f"AP fw_startaddr 0x{fw_start:08X} != 0x{AP_FW_START:08X}")
        sig_algo = struct.unpack_from("<I", header, 152)[0]  # unused this phase, reported only

        image = bytearray(b"\xFF" * BANK1_SIZE)
        bl_code_end = None
        for addr, blob in bl_segments:
            place(image, addr, blob, "BL ELF")
            if addr < CRC_START:
                end = addr + len(blob) - 1
                if end >= AP_HEADER:
                    raise InputError(f"BL segment reaches AP header area: end 0x{end:08X}")
                bl_code_end = end if bl_code_end is None else max(bl_code_end, end)
        if bl_code_end is None:
            raise InputError("BL ELF has no code segment below the CRC area")
        place(image, AP_HEADER, ap_bin, "AP bin")

        n_bl = verify_subset(image, BANK1_BASE, bl_code_end, "BL")
        ap_end = AP_HEADER + 512 + fw_size - 1
        n_ap = verify_subset(image, AP_HEADER, ap_end, "AP")
        Path(args.out).write_bytes(bytes(image))
        print(f"merged: {args.out} ({BANK1_SIZE} bytes, flash at 0x{BANK1_BASE:08X})")
        print(f"BL subset 0x{BANK1_BASE:08X}:0x{bl_code_end:08X} ({n_bl} sections) CRC OK")
        print(f"AP subset 0x{AP_HEADER:08X}:0x{ap_end:08X} fw_size={fw_size} "
              f"sig_algo={sig_algo} (unused, STL only) ({n_ap} sections) CRC OK")
        print("VERIFY PASS")
        return 0
    except InputError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2
    except OSError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
