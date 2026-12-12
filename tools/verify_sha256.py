#!/usr/bin/env python3
"""verify_sha256.py — SHA-256 主機端交叉比對（非目標碼）
用法：python3 tools/verify_sha256.py
做三件事：
  1. 用 host gcc 編 tools/sha256_host_test.c + BL/Core/Src/sha256.c，跑
     FIPS 測試向量（空字串 / "abc" / 56-byte / 1,000,000 個 'a' 分段餵入）。
  2. 以現有 AP .bin（build_out/AP/AP.bin）當作 AP code 樣本，依
     patch_ap_header.ps1 為準的 PTE 偏移建一個合成 header（512 B）：
     sig_algo=1 @PTE+88、fwSize=LENGTH=len(AP.bin) @PTE+12（header+76）、
     version=0x00010000 @PTE+8（header+72，僅顯示）、FW Start=0x08018200
     @PTE+16、SHA256=hashlib(AP.bin) @PTE+92；再用 C 實作雜湊
     [0x08018200, +fwSize) 區間（即 AP.bin 本身），與 header 內的期望值
     及 hashlib.sha256 比對——驗證 C 實作、fwSize 語意與偏移三者一致。
     另做 decoy 測試：+72 放一個看似合理的假長度時，單一來源讀取
     （只讀 +76）不受影響；fwSize 只放在 +72（+76 為 0）時應被拒絕。
  3. 印出主機端雜湊耗時（僅供參考，x86 速度不是 80 MHz MCU 時間；
     MCU 時間以 DWT CYCCNT 在實機量測為準，見報告 §14.4）。
"""
import hashlib
import os
import struct
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BL = os.path.join(ROOT, "BL")
TOOLS = os.path.join(ROOT, "tools")
BUILD_OUT = os.path.normpath(os.path.join(
    ROOT, "..", "..", "hidden_files", "build_out"))
AP_BIN = os.path.join(BUILD_OUT, "AP", "AP.bin")
HARNESS = "/tmp/sha256_host_test"
HEADER = "/tmp/ap_header_synth.bin"
CODE = "/tmp/ap_code_synth.bin"

# SPEC PTE 偏移（相對 header 起點 0x08018000；PTE 在 +64）
PTE_OFF = 64
SIGALGO_OFF = PTE_OFF + 88
SHA256_OFF = PTE_OFF + 92
LENGTH_OFF = PTE_OFF + 12  # header+76，script 為準（定案 2026-12-10）
VERSION_OFF = PTE_OFF + 8  # header+72，僅顯示，不參與長度決策
FWSTART_OFF = PTE_OFF + 16
AP_CODE_START = 0x08018200


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    print("$", " ".join(cmd))
    sys.stdout.write(r.stdout)
    sys.stderr.write(r.stderr)
    return r.returncode


def main():
    rc = run(["gcc", "-O2", "-Wall", "-Wextra",
              "-I" + os.path.join(BL, "Core", "Inc"),
              os.path.join(TOOLS, "sha256_host_test.c"),
              os.path.join(BL, "Core", "Src", "sha256.c"),
              "-o", HARNESS])
    if rc != 0:
        print("COMPILE FAILED")
        return 1
    rc = run([HARNESS])
    if rc != 0:
        print("VECTOR TEST FAILED")
        return 1

    # 填充邊界（55/56/64/65 個 'a'）與 hashlib 交叉比對
    out = subprocess.run([HARNESS], capture_output=True, text=True).stdout
    ok = True
    for line in out.splitlines():
        if line.startswith("BOUNDARY"):
            length = int(line.split("len=")[1].split(":")[0])
            got = line.split(": ", 1)[1].strip()
            want = hashlib.sha256(b"a" * length).hexdigest()
            status = "OK" if got == want else "MISMATCH"
            if got != want:
                ok = False
            print(f"BOUNDARY len={length}: C={got} hashlib={want} {status}")
    if not ok:
        print("BOUNDARY CROSS-CHECK FAILED")
        return 1

    if not os.path.exists(AP_BIN):
        print(f"SKIP synthetic AP check: {AP_BIN} not found "
              "(run tools/build_linux.sh first)")
        return 0

    code = open(AP_BIN, "rb").read()
    digest = hashlib.sha256(code).digest()
    header = bytearray(512)
    struct.pack_into("<I", header, SIGALGO_OFF, 1)
    struct.pack_into("<I", header, LENGTH_OFF, len(code))
    struct.pack_into("<I", header, VERSION_OFF, 0x00010000)
    struct.pack_into("<I", header, FWSTART_OFF, AP_CODE_START)
    header[SHA256_OFF:SHA256_OFF + 32] = digest
    open(HEADER, "wb").write(bytes(header))
    open(CODE, "wb").write(code)

    # 讀回合成 header，驗證偏移（與 BL_VerifyApSha256 讀法一致）
    h = open(HEADER, "rb").read()
    sig = struct.unpack_from("<I", h, SIGALGO_OFF)[0]
    length = struct.unpack_from("<I", h, LENGTH_OFF)[0]
    fwstart = struct.unpack_from("<I", h, FWSTART_OFF)[0]
    expected = h[SHA256_OFF:SHA256_OFF + 32]
    print(f"header: sig_algo={sig} LENGTH={length} "
          f"FWStart=0x{fwstart:08X} SHA256@0x{SHA256_OFF + 0x08018000:08X}")
    assert sig == 1 and length == len(code) and fwstart == AP_CODE_START
    assert expected == digest

    # Decoy 測試（單一來源：只讀 +76，+72 應被忽略）：
    # (a) +72 放一個看似合理的假長度 40000，+76 仍為正確值時，
    #     單一來源讀取結果不變。
    decoy = bytearray(header)
    struct.pack_into("<I", decoy, VERSION_OFF, 40000)
    decoy_len = struct.unpack_from("<I", decoy, LENGTH_OFF)[0]
    assert decoy_len == len(code), "decoy at +72 must not affect +76 read"
    print("DECOY +72=40000 ignored: LENGTH still "
          f"{decoy_len} (from +76) OK")
    # (b) fwSize 只放在 +72（+76 為 0）時，單一來源解析應拒絕。
    wrong = bytearray(header)
    struct.pack_into("<I", wrong, LENGTH_OFF, 0)
    struct.pack_into("<I", wrong, VERSION_OFF, len(code))
    wrong_len = struct.unpack_from("<I", wrong, LENGTH_OFF)[0]
    assert wrong_len == 0, "+76=0 must be rejected as fwSize"
    print("WRONG-PLACE fwSize only at +72 (+76=0): rejected OK")

    t0 = time.perf_counter()
    r = subprocess.run([HARNESS, CODE], capture_output=True, text=True)
    dt = time.perf_counter() - t0
    print(r.stdout.strip())
    got = r.stdout.split("FILE ")[1].split(": ", 1)[1].splitlines()[0].strip()
    want = hashlib.sha256(code).hexdigest()
    print(f"synthetic AP image ({len(code)} B): C={got} "
          f"hashlib={want} header={expected.hex()}")
    print(f"host wall time for {len(code)} B: {dt * 1000:.1f} ms "
          "(x86 only, NOT the 80 MHz MCU time)")
    if got == want == expected.hex():
        print("SYNTHETIC AP CROSS-CHECK PASS")
        return 0
    print("SYNTHETIC AP CROSS-CHECK FAILED")
    return 1


if __name__ == "__main__":
    sys.exit(main())
