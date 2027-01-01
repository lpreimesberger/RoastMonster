#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
#
# Usage: ./flash.sh color    Freenove 2.8" colour touch (FNK0104B)
#        ./flash.sh bw       Waveshare 4.2" black & white RLCD
#        add --build-only to compile without touching a board
#
# Plug in ONE board at a time. The first flash remembers the board's USB serial
# (its MAC), and later runs refuse to put the other firmware on it.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

case "${1:-}" in
    color) ENV=freenove_esp32s3_28touch; NAME='Freenove 2.8" colour' ;;
    bw)    ENV=waveshare_esp32s3_rlcd42; NAME='Waveshare 4.2" black & white' ;;
    *)     echo "usage: $0 color|bw [--build-only]" >&2; exit 2 ;;
esac

pio run -e "$ENV"
[ "${2:-}" = "--build-only" ] && exit 0

shopt -s nullglob
PORTS=(/dev/serial/by-id/usb-Espressif_*)
if [ "${#PORTS[@]}" -ne 1 ]; then
    echo "Found ${#PORTS[@]} ESP32 boards; need exactly 1." >&2
    echo "If yours is plugged in but missing: hold BOOT, tap RESET, release BOOT." >&2
    exit 1
fi
PORT="${PORTS[0]}"
ID="$(basename "$PORT")"

KNOWN="${XDG_CONFIG_HOME:-$HOME/.config}/bulletspy-boards"
mkdir -p "$(dirname "$KNOWN")"
touch "$KNOWN"
SAVED="$(awk -v id="$ID" '$1 == id { print $2 }' "$KNOWN")"
if [ -n "$SAVED" ] && [ "$SAVED" != "$ENV" ]; then
    echo "STOP: this board was last flashed as $SAVED, not $ENV." >&2
    echo "If that record is wrong, delete its line in $KNOWN." >&2
    exit 1
fi
if [ -z "$SAVED" ]; then
    echo "New board: $ID"
    read -r -p "Is the board plugged in right now the $NAME one? Type yes: " ANSWER
    [ "$ANSWER" = "yes" ] || { echo "Nothing flashed."; exit 1; }
fi

# PlatformIO's bundled esptool 4.5.1 failed on the Freenove's USB, so use a current one.
TOOL="${XDG_CACHE_HOME:-$HOME/.cache}/bulletspy-esptool"
if [ ! -x "$TOOL/bin/python" ] || ! "$TOOL/bin/python" -c 'import esptool' 2>/dev/null; then
    python3 -m venv "$TOOL"
    "$TOOL/bin/pip" install --quiet esptool
fi

BUILD=".pio/build/$ENV"
BOOT_APP0="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"
"$TOOL/bin/python" -m esptool --chip esp32s3 --port "$PORT" --baud 460800 \
    write_flash --flash_mode keep --flash_freq keep --flash_size 16MB \
    0x0 "$BUILD/bootloader.bin" \
    0x8000 "$BUILD/partitions.bin" \
    0xe000 "$BOOT_APP0" \
    0x10000 "$BUILD/firmware.bin"

[ -n "$SAVED" ] || echo "$ID $ENV" >> "$KNOWN"
echo "Done: $NAME flashed."
