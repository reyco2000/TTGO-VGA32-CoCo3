#!/usr/bin/env bash
# license:BSD-3-Clause
# copyright-holders:Reinaldo Torres
# ============================================================================
#  COCO3  TTGO-VGA32
#  tools/build_firmware.sh
#  Written by Reinaldo Torres & Claude Code Opus 5.5
# ----------------------------------------------------------------------------
#  Builds the firmware in its two flavours, standalone and ESP32_Bootloader.
#  A port of TTGO-VGA32-COCO's tools/build_firmware.sh (same author), driven by
#  PlatformIO in place of arduino-cli.
# ============================================================================
#
#   standalone  env:ttgo. One merged image, flashed over USB at 0x0 (bootloader,
#               partition table, boot_app0 and the app in one .bin).
#               ->  dist/coco3-ttgovga-<version>-<sha>-firmware.bin
#
#   bootloader  env:ttgo_bootloader (-DBUILD_TARGET=1, so setup() erases otadata).
#               A bare app image for ESP32_Bootloader's SD-card menu
#               (https://github.com/ESP-WORKS/ESP32_Bootloader).
#               ->  dist/sdcard/CoCo3/{firmware.bin,version.txt}
#
# The two differ only by that define: no source is edited. Both are release builds, so the
# script adds -DNO_PERF_LOG (no once-a-second `perf frames=...` line on Serial); env:ttgo is
# otherwise the same build as `pio run -e ttgo`, which keeps the line. See
# docs/esp32-bootloader.md.
#
# Usage:  tools/build_firmware.sh [both|standalone|bootloader]      (default both)
#
#   VERSION_STRING=...     replaces what version.txt says (by default
#                          <FIRMWARE_VERSION>-<git short sha>, -dirty if the tree is).
#   PLATFORMIO_BUILD_DIR   honoured, as pio itself does (default .pio/build).
#   PLATFORMIO_BUILD_FLAGS honoured: what the caller passes is kept, and -DNO_PERF_LOG is
#                          appended to it.
#   PERF_LOG=1             keep the perf line in this script's build (no -DNO_PERF_LOG).
#   SOURCE_DATE_EPOCH=...  the build date About shows, in seconds since 1970 UTC, in
#                          place of today (see extra_script_build_date.py). The
#                          2027-01-01 release: SOURCE_DATE_EPOCH=1798804800.
#
# The script only builds and stages files under dist/. It never uploads, never
# opens a serial port and never writes to an SD card: it prints the commands.
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$PROJECT_DIR"

TARGET="${1:-both}"
case "$TARGET" in
both | standalone | bootloader) ;;
*)
    echo "ERROR: unknown target '$TARGET' (expected: both, standalone, bootloader)" >&2
    exit 1
    ;;
esac

# build_target.h and version.h are the single source of truth: nothing is repeated here.
header_define() {   # header_define <file> <name>: the value of #define <name> <value>, quotes removed
    sed -n "s/^#define[[:space:]]\+$2[[:space:]]\+\"\{0,1\}\([^\" ]*\)\"\{0,1\}.*/\1/p" "$1" | head -1
}
VERSION="$(header_define src/platform/version.h FIRMWARE_VERSION)"
MENU_NAME="$(header_define src/platform/build_target.h BOOTLOADER_MENU_NAME)"
OTA0_HEX="$(header_define src/platform/build_target.h BOOTLOADER_OTA0_MAX_BYTES)"
if [[ -z "$VERSION" || -z "$MENU_NAME" || -z "$OTA0_HEX" ]]; then
    echo "ERROR: could not read FIRMWARE_VERSION, BOOTLOADER_MENU_NAME or BOOTLOADER_OTA0_MAX_BYTES" >&2
    exit 1
fi
OTA0_MAX_BYTES=$((OTA0_HEX))

# The git state, read before anything is built (a build writes nothing git tracks, but
# this keeps the answer about the sources only). dist/ is in .gitignore.
SHA="$(git rev-parse --short HEAD 2>/dev/null || echo nogit)"
DIRTY=""
if [[ -n "$(git status --porcelain --untracked-files=no 2>/dev/null)" ]]; then
    DIRTY="-dirty"
fi

# The release flags, exported once for every pio call below. The envdump in flash_params
# must see the same flags as the build: pio re-checks the config, and a different one wipes
# the build directory.
PLATFORMIO_BUILD_FLAGS="${PLATFORMIO_BUILD_FLAGS:-}"
if [[ "${PERF_LOG:-0}" != "1" ]]; then
    PLATFORMIO_BUILD_FLAGS="${PLATFORMIO_BUILD_FLAGS:+$PLATFORMIO_BUILD_FLAGS }-DNO_PERF_LOG"
fi
export PLATFORMIO_BUILD_FLAGS

PIO="${PIO:-pio}"
command -v "$PIO" >/dev/null || PIO="$HOME/.platformio/penv/bin/pio"
BUILD_ROOT="${PLATFORMIO_BUILD_DIR:-$PROJECT_DIR/.pio/build}"
DIST="$PROJECT_DIR/dist"

# nm and objdump: the highest toolchain-xtensa-esp32 installed.
TCBIN="$(ls -d "$HOME"/.platformio/packages/toolchain-xtensa-esp32*/bin 2>/dev/null | sort -V | tail -1)"
if [[ -z "$TCBIN" || ! -x "$TCBIN/xtensa-esp32-elf-objdump" || ! -x "$TCBIN/xtensa-esp32-elf-nm" ]]; then
    echo "ERROR: no xtensa-esp32 toolchain under ~/.platformio/packages (build env:ttgo once)" >&2
    exit 1
fi

# --------------------------------------------------------------------------
# helpers
# --------------------------------------------------------------------------

# pio_build <env>: build it, in BUILD_ROOT/<env>.
pio_build() {
    echo "==> [$1] PLATFORMIO_BUILD_FLAGS='$PLATFORMIO_BUILD_FLAGS' pio run -e $1"
    "$PIO" run -e "$1"
}

# flash_params <env>: from PIO's own environment (pio run -t envdump), what `pio run -t
# upload` would write: sets PYTHONEXE, ESPTOOL, FLASH_MODE, FLASH_FREQ, FLASH_SIZE,
# APP_OFFSET, PARTITIONS_CSV and EXTRA_IMAGES ("<offset> <file>" per line: the second-stage
# bootloader, the partition table and the boot_app0 of the framework this build used).
# Flash mode and frequency are mapped as the platform's builder/main.py does.
flash_params() {
    local dump
    dump="$("$PIO" run -e "$1" -t envdump 2>/dev/null)" || { echo "ERROR: pio run -e $1 -t envdump failed" >&2; exit 1; }
    local parsed
    parsed="$("$HOME/.platformio/penv/bin/python" -I -c '
import re, sys
d = sys.stdin.read()
def one(key):
    m = re.search(r"^\s*\x27" + key + r"\x27: \x27([^\x27]*)\x27", d, re.M)
    if not m: sys.exit("envdump has no " + key)
    return m.group(1)
mode = one("BOARD_FLASH_MODE")
if mode in ("qio", "qout"): mode = "dio"
freq = str(int(int(one("BOARD_F_FLASH").rstrip("L")) // 1000000)) + "m"
m = re.search(r"\x27--flash_size\x27,\s*\x27([^\x27]+)\x27", d)
if not m: sys.exit("envdump has no --flash_size in UPLOADERFLAGS")
m2 = re.search(r"\x27FLASH_EXTRA_IMAGES\x27: \[(.*?)\]", d, re.S)
if not m2: sys.exit("envdump has no FLASH_EXTRA_IMAGES")
imgs = re.findall(r"\(\s*\x27(0x[0-9a-fA-F]+)\x27,\s*\x27([^\x27]+)\x27\)", m2.group(1))
if not imgs: sys.exit("FLASH_EXTRA_IMAGES is empty")
print("PYTHONEXE=" + one("PYTHONEXE"))
print("ESPTOOL=" + one("UPLOADER"))
print("FLASH_MODE=" + mode)
print("FLASH_FREQ=" + freq)
print("FLASH_SIZE=" + m.group(1))
print("APP_OFFSET=" + one("ESP32_APP_OFFSET"))
print("PARTITIONS_CSV=" + one("PARTITIONS_TABLE_CSV"))
for off, f in imgs: print("IMAGE=" + off + " " + f)
' <<<"$dump")" || { echo "ERROR: could not read the flash settings from 'pio run -e $1 -t envdump'" >&2; exit 1; }
    EXTRA_IMAGES=""
    local line
    while IFS= read -r line; do
        case "$line" in
        PYTHONEXE=*) PYTHONEXE="${line#*=}" ;;
        ESPTOOL=*) ESPTOOL="${line#*=}" ;;
        FLASH_MODE=*) FLASH_MODE="${line#*=}" ;;
        FLASH_FREQ=*) FLASH_FREQ="${line#*=}" ;;
        FLASH_SIZE=*) FLASH_SIZE="${line#*=}" ;;
        APP_OFFSET=*) APP_OFFSET="${line#*=}" ;;
        PARTITIONS_CSV=*) PARTITIONS_CSV="${line#*=}" ;;
        IMAGE=*) EXTRA_IMAGES+="${line#*=}"$'\n' ;;
        esac
    done <<<"$parsed"
}

# require_artifacts <file>...
require_artifacts() {
    local f
    for f in "$@"; do
        [[ -f "$f" ]] || { echo "ERROR: missing build artifact $f" >&2; exit 1; }
    done
}

# Every ESP32 app image starts with 0xE9. A merged image starts with the bootloader's
# 0xFF padding instead, and ESP32_Bootloader would flash it into ota_0 as garbage.
assert_bare_app_image() {
    local magic
    magic="$(head -c1 "$1" | od -An -tx1 | tr -d ' \n')"
    if [[ "$magic" != "e9" ]]; then
        echo "ERROR: $1 starts with 0x$magic, not 0xE9: not a bare app image" >&2
        exit 1
    fi
    echo "    bare app image (0xE9 magic)       ok"
}

# assert_otadata_erase <elf> present|absent
#
# Proves whether -DBUILD_TARGET=1 reached main.cpp. A define that never landed gives a
# standalone app under a bootloader name, which boots past the menu forever; one that
# leaked would erase otadata on a USB-flashed board. esp_partition_* is linked into every
# build, so nm alone proves nothing: this disassembles setup() itself. Present means the
# first call setup() makes is to esp_partition_find_first (bootloader_release_otadata
# inlined) or to bootloader_release_otadata, and that the erase sequence (find_first then
# erase_range) is there. Absent means setup() and anything it calls by that name have no
# esp_partition_* call at all.
assert_otadata_erase() {
    local elf="$1" want="$2" line addr size calls first helper=""
    line="$("$TCBIN/xtensa-esp32-elf-nm" -S "$elf" | awk '($4=="setup" || $4=="_Z5setupv") && ($3=="T" || $3=="t") {print $1, $2; exit}')"
    if [[ -z "$line" ]]; then
        echo "ERROR: no setup() in $elf: cannot check the otadata erase" >&2
        exit 1
    fi
    read -r addr size <<<"$line"
    # call0/call8/callx targets, in order, as objdump names them: "call8 400d1234 <name>".
    calls="$("$TCBIN/xtensa-esp32-elf-objdump" -d --no-show-raw-insn \
        --start-address="0x$addr" --stop-address="$((0x$addr + 0x$size))" "$elf" \
        | sed -n 's/.*\tcall[0-9x]*[[:space:]].*<\([^>+]*\)[^>]*>.*/\1/p')"
    first="$(head -1 <<<"$calls")"
    if grep -q 'bootloader_release_otadata' <<<"$calls"; then
        # Not inlined: look inside it as well.
        local h
        h="$("$TCBIN/xtensa-esp32-elf-nm" -S "$elf" | awk '$4 ~ /bootloader_release_otadata/ {print $1, $2; exit}')"
        if [[ -n "$h" ]]; then
            read -r addr size <<<"$h"
            helper="$("$TCBIN/xtensa-esp32-elf-objdump" -d --no-show-raw-insn \
                --start-address="0x$addr" --stop-address="$((0x$addr + 0x$size))" "$elf" \
                | sed -n 's/.*\tcall[0-9x]*[[:space:]].*<\([^>+]*\)[^>]*>.*/\1/p')"
        fi
    fi
    local all
    all="$(printf '%s\n%s\n' "$calls" "$helper")"
    if [[ "$want" == "present" ]]; then
        case "$first" in
        esp_partition_find_first | *bootloader_release_otadata*) ;;
        *)
            echo "ERROR: setup()'s first call is '$first', not the otadata erase." >&2
            echo "       -DBUILD_TARGET=1 did not reach main.cpp, or the erase is not first:" >&2
            echo "       the board would never return to the ESP32_Bootloader menu." >&2
            exit 1
            ;;
        esac
        if ! grep -qx esp_partition_find_first <<<"$all" || ! grep -qx esp_partition_erase_range <<<"$all"; then
            echo "ERROR: setup() does not call esp_partition_find_first and esp_partition_erase_range." >&2
            exit 1
        fi
        echo "    otadata erase first in setup()    ok (first call: $first)"
    else
        if grep -q 'esp_partition_' <<<"$all" || [[ -n "$helper" ]]; then
            echo "ERROR: the standalone build erases otadata in setup(): BUILD_TARGET leaked." >&2
            exit 1
        fi
        echo "    otadata erase absent from setup() ok"
    fi
}

# app_slot_bytes <partitions.csv> <subtype>: the size of the first app partition of that
# subtype (ota_0 or factory), from the table the build used.
app_slot_bytes() {
    "$PYTHONEXE" -I -c '
import sys
for raw in open(sys.argv[1]):
    f = [x.strip() for x in raw.split("#")[0].split(",")]
    if len(f) >= 5 and f[1] == "app" and f[2] == sys.argv[2]:
        s = f[4].upper()
        n = int(s[:-1], 0) * (1024 if s.endswith("K") else 1048576) if s[-1:] in ("K", "M") else int(s, 0)
        print(n); break
' "$1" "$2"
}

# --------------------------------------------------------------------------
# standalone: one merged image, flashed at 0x0
# --------------------------------------------------------------------------

build_standalone() {
    local env=ttgo out_dir="$BUILD_ROOT/ttgo"
    local out="$DIST/coco3-ttgovga-${VERSION}-${SHA}${DIRTY}-firmware.bin"

    pio_build "$env"
    require_artifacts "$out_dir/firmware.bin" "$out_dir/firmware.elf"
    assert_otadata_erase "$out_dir/firmware.elf" absent
    assert_bare_app_image "$out_dir/firmware.bin"

    flash_params "$env"
    local args=() off file
    while read -r off file; do
        [[ -n "$off" ]] || continue
        require_artifacts "$file"
        args+=("$off" "$file")
    done <<<"$EXTRA_IMAGES"
    args+=("$APP_OFFSET" "$out_dir/firmware.bin")

    local size slot
    size="$(stat -c%s "$out_dir/firmware.bin")"
    slot="$(app_slot_bytes "$PARTITIONS_CSV" ota_0)"
    [[ -n "$slot" ]] || slot="$(app_slot_bytes "$PARTITIONS_CSV" factory)"
    if [[ -z "$slot" ]]; then
        echo "ERROR: no app slot in $PARTITIONS_CSV" >&2
        exit 1
    fi
    if (( size > slot )); then
        echo "ERROR: the app is $size bytes; its slot holds $slot" >&2
        exit 1
    fi

    echo "==> [$env] merge_bin -> $(basename "$out")"
    echo "    flash: mode $FLASH_MODE, freq $FLASH_FREQ, size $FLASH_SIZE (from pio's envdump)"
    local i
    for ((i = 0; i < ${#args[@]}; i += 2)); do
        echo "    ${args[i]}  ${args[i + 1]}"
    done
    mkdir -p "$DIST"
    "$PYTHONEXE" "$ESPTOOL" --chip esp32 merge_bin -o "$out" \
        --flash_mode "$FLASH_MODE" --flash_freq "$FLASH_FREQ" --flash_size "$FLASH_SIZE" \
        "${args[@]}"

    STANDALONE_OUT="$out"
    STANDALONE_SIZE="$(stat -c%s "$out")"
    STANDALONE_APP="$size"
    STANDALONE_SLOT="$slot"
}

# --------------------------------------------------------------------------
# bootloader: a bare app image staged for the SD card
# --------------------------------------------------------------------------

build_bootloader() {
    local env=ttgo_bootloader out_dir="$BUILD_ROOT/ttgo_bootloader"
    local stage="$DIST/sdcard/$MENU_NAME"
    local app="$out_dir/firmware.bin"

    pio_build "$env"
    require_artifacts "$app" "$out_dir/firmware.elf"
    assert_otadata_erase "$out_dir/firmware.elf" present
    assert_bare_app_image "$app"

    local size
    size="$(stat -c%s "$app")"
    if (( size > OTA0_MAX_BYTES )); then
        echo "ERROR: the app is $size bytes; ESP32_Bootloader's ota_0 holds $OTA0_MAX_BYTES" >&2
        exit 1
    fi

    # version.txt is all ESP32_Bootloader compares: a new value reflashes ota_0. The sha
    # makes every commit a new value.
    local version_string="${VERSION_STRING:-${VERSION}-${SHA}${DIRTY}}"
    if [[ -n "$DIRTY" ]]; then
        echo "WARNING: the working tree has uncommitted changes: this build is '$version_string'." >&2
        echo "         Do not release it; a later dirty build of the same commit would not reflash." >&2
    fi

    rm -rf "$stage"
    mkdir -p "$stage"
    cp "$app" "$stage/firmware.bin"
    printf '%s\n' "$version_string" >"$stage/version.txt"

    BOOTLOADER_OUT="$stage"
    BOOTLOADER_SIZE="$size"
    BOOTLOADER_VERSION="$version_string"
}

# --------------------------------------------------------------------------

STANDALONE_OUT=""
STANDALONE_SIZE=0
STANDALONE_APP=0
STANDALONE_SLOT=0
BOOTLOADER_OUT=""
BOOTLOADER_SIZE=0
BOOTLOADER_VERSION=""

echo "==> CoCo 3 TTGO-VGA32 $VERSION ($SHA$DIRTY), target: $TARGET, build dir: $BUILD_ROOT"
if [[ "$TARGET" == "both" || "$TARGET" == "standalone" ]]; then
    build_standalone
fi
if [[ "$TARGET" == "both" || "$TARGET" == "bootloader" ]]; then
    build_bootloader
fi

echo
echo "==> Done"
if [[ -n "$STANDALONE_OUT" ]]; then
    echo "  standalone (USB, flash at 0x0)"
    echo "    $STANDALONE_OUT  ($((STANDALONE_SIZE / 1024)) KB merged)"
    echo "    app $STANDALONE_APP bytes of app0's $STANDALONE_SLOT ($(((STANDALONE_SLOT - STANDALONE_APP) / 1024)) KB free)"
    echo "    to flash it (not done here):"
    echo "      esptool.py --chip esp32 -p <port> write_flash 0x0 $(basename "$STANDALONE_OUT")"
fi
if [[ -n "$BOOTLOADER_OUT" ]]; then
    echo "  ESP32_Bootloader (SD card)"
    echo "    $BOOTLOADER_OUT/firmware.bin  $BOOTLOADER_SIZE bytes of ota_0's $OTA0_MAX_BYTES ($(((OTA0_MAX_BYTES - BOOTLOADER_SIZE) / 1024)) KB free)"
    echo "    $BOOTLOADER_OUT/version.txt   $BOOTLOADER_VERSION"
    echo "    to install it (not done here), copy the '$MENU_NAME' folder to the SD card's root:"
    echo "      cp -r $BOOTLOADER_OUT /media/\$USER/<SD>/"
fi
