#!/usr/bin/env bash
# Builds and runs the desktop C++ tests. Needs AillioLib, which PlatformIO downloads:
#   cd esp32 && pio pkg install -e waveshare_esp32s3_rlcd42
set -euo pipefail
cd "$(dirname "$0")/.."
LIB=.pio/libdeps/waveshare_esp32s3_rlcd42/AillioLib
[ -d "$LIB" ] || { echo "AillioLib missing. Run: pio pkg install -e waveshare_esp32s3_rlcd42" >&2; exit 1; }
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
for f in "$LIB"/src/*.c; do
  gcc -std=c99 -O2 -I"$LIB/include" -c "$f" -o "$OUT/$(basename "$f" .c).o"
done
g++ -std=c++17 -O2 -Wall -Wextra -I"$LIB/include" test/test_native.cpp "$OUT"/*.o -lm -o "$OUT/native"
g++ -std=c++17 -O2 -Wall -Wextra test/test_max31856.cpp -o "$OUT/max31856"
"$OUT/native"
"$OUT/max31856"
