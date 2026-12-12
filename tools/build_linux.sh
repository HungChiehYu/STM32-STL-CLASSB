#!/bin/bash
# build_linux.sh - Linux offline BL/AP build for verification ONLY (R-21)
# Usage: ./tools/build_linux.sh [BL|AP|all] [toolchain_dir]
#   toolchain_dir: arg 2, else $ARM_GNU, else the pinned local default
#   below. Output dir: $BUILD_OUT, else ../../hidden_files/build_out
#   relative to the project root (override when the tree is copied).
#
# NOT equivalent to a CubeIDE build - known differences (do not claim
# CubeIDE/Windows verification from this script):
#   - Toolchain: Arm GNU 13.3.Rel1 here vs CubeIDE bundled GNU
#     14.3.rel1 (CubeIDE 2.3.0) / user Windows CubeIDE 1.10.0 bundled
#     toolchain (version to record on the Windows machine).
#   - Flags: -Og -g3 -DDEBUG here (Debug-like) vs CubeIDE Debug -O0 /
#     Release -Os; optimization changes size and timing.
#   - Sources: glob of Core/Drivers/Middlewares here vs CubeIDE
#     sourceEntries; a directory missing from sourceEntries (the BL
#     Middlewares bug) is NOT caught here - use
#     tools/check_cubemx_regen.py and a real CubeIDE build.
#   - No post-build: no header patch, no CubeProgrammer -sl CRC, no
#     STL CRC. AP.bin here includes the 512 B header (fw_size=0,
#     unpatched) and must never be flashed as a delivery image.
# Pinned versions are listed in WINDOWS_BUILD_GUIDE.md.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TC="${2:-${ARM_GNU:-$HOME/workspace/goals/stm32l4-class-b-stl-integration-for-l496rg/hidden_files/toolchain/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-eabi}}"
GCC="$TC/bin/arm-none-eabi-gcc"
OBJCOPY="$TC/bin/arm-none-eabi-objcopy"
SIZE="$TC/bin/arm-none-eabi-size"
OUT="${BUILD_OUT:-$ROOT/../../hidden_files/build_out}"
[ -x "$GCC" ] || { echo "ERROR: $GCC not found (install Arm GNU Toolchain or set ARM_GNU)" >&2; exit 1; }
echo "toolchain: $("$GCC" --version | head -n 1)"
echo "output: $OUT (verification only, not a CubeIDE build)"

BASE_CFLAGS="-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard \
  -std=gnu11 -Og -g3 -ffunction-sections -fdata-sections -Wall \
  -DUSE_HAL_DRIVER -DSTM32L496xx -DDEBUG"

build_one() {
  local P="$1"
  local DIR="$ROOT/$P"
  local BDIR="$OUT/$P"
  mkdir -p "$BDIR"
  local CFLAGS="$BASE_CFLAGS"
  local INCS="-I$DIR/Core/Inc -I$DIR/Drivers/STM32L4xx_HAL_Driver/Inc \
    -I$DIR/Drivers/STM32L4xx_HAL_Driver/Inc/Legacy \
    -I$DIR/Drivers/CMSIS/Device/ST/STM32L4xx/Include \
    -I$DIR/Drivers/CMSIS/Include \
    -I$DIR/Middlewares/ST/STM32_Safety_STL/Inc"
  local SRCS="$DIR/Core/Src/*.c $DIR/Core/Startup/*.s \
    $DIR/Drivers/STM32L4xx_HAL_Driver/Src/*.c \
    $DIR/Middlewares/ST/STM32_Safety_STL/Src/*.c"
  if [ "$P" = "AP" ]; then
    INCS="$INCS -I$DIR/Middlewares/ST/STM32_SMBus_Stack/inc \
      -I$DIR/SMBus_PMBus_Stack/App -I$DIR/SMBus_PMBus_Stack/Target"
    SRCS="$SRCS $DIR/Middlewares/ST/STM32_SMBus_Stack/src/*.c \
      $DIR/SMBus_PMBus_Stack/App/*.c $DIR/SMBus_PMBus_Stack/Target/*.c"
    CFLAGS="$CFLAGS -DUSER_VECT_TAB_ADDRESS -DVECT_TAB_OFFSET=0x18200"
  fi
  echo "=== building $P ==="
  # shellcheck disable=SC2086
  (cd "$DIR" && $GCC $CFLAGS $INCS $SRCS \
      -L"$DIR/Middlewares/ST/STM32_Safety_STL/Lib" -l:STL_Lib.a \
      -TSTM32L496RGTX_FLASH.ld -Wl,-Map="$BDIR/$P.map" \
      --specs=nano.specs -Wl,--gc-sections \
      -Wl,--start-group -lc -lm -Wl,--end-group \
      -o "$BDIR/$P.elf")
  "$OBJCOPY" -O binary "$BDIR/$P.elf" "$BDIR/$P.bin"
  "$SIZE" "$BDIR/$P.elf"
  local BIN_SIZE
  BIN_SIZE="$(stat -c%s "$BDIR/$P.bin")"
  if [ "$P" = "BL" ] && [ "$BIN_SIZE" -gt 98304 ]; then
    echo "ERROR: BL.bin $BIN_SIZE B exceeds 96 KB budget" >&2; exit 1
  fi
  # AP.bin = 512 B header + FW (max 423424 B); CRC area not included.
  if [ "$P" = "AP" ] && [ "$BIN_SIZE" -gt 423936 ]; then
    echo "ERROR: AP.bin $BIN_SIZE B exceeds header+FW budget 423936 B" >&2; exit 1
  fi
  echo "--- $P built: $BDIR/$P.elf (bin $BIN_SIZE B, unpatched/no STL CRC) ---"
}

TARGET="${1:-all}"
case "$TARGET" in
  BL) build_one BL ;;
  AP) build_one AP ;;
  all) build_one BL; build_one AP ;;
  *) echo "usage: $0 [BL|AP|all] [toolchain_dir]" >&2; exit 2 ;;
esac
