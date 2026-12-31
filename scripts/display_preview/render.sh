#!/usr/bin/env bash
# Renders the touch display pages on the host: PNGs per page and docs/display-pages.png.
# Usage: scripts/display_preview/render.sh [output folder]
set -euo pipefail

tool="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$tool/../.." && pwd)"
out="${1:-${TMPDIR:-/tmp}/display_preview}"
libdeps="$repo/.pio/libdeps/esp32s3"
gfx="$libdeps/Adafruit GFX Library"

if [[ ! -d "$gfx" || ! -d "$libdeps/ArduinoJson" ]]; then
    echo "Missing libraries in $libdeps; run 'pio pkg install -e esp32s3' first." >&2
    exit 1
fi

mkdir -p "$out/obj"

includes=(-I "$tool/host" -I "$repo/include" -I "$repo/include/config" -I "$repo/include/modules"
          -I "$repo/include/display" -I "$repo/src/display" -I "$gfx" -I "$libdeps/ArduinoJson/src")
sources=("$repo"/src/display/*.cpp "$repo/src/logger.cpp" "$repo/src/tick.cpp"
         "$gfx/Adafruit_GFX.cpp" "$tool/readings.cpp" "$tool/preview.cpp")

# ARDUINO is defined for Print-style overrides; ArduinoJson must not expect the rest of the core
flags=(-std=gnu++17 -O1 -DARDUINO=10819 -DARDUINOJSON_ENABLE_PROGMEM=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=0
       -DARDUINOJSON_ENABLE_ARDUINO_STREAM=0 -DARDUINOJSON_ENABLE_ARDUINO_PRINT=0)

objects=()
for source in "${sources[@]}"; do
    name="$(basename "$source")"
    object="$out/obj/${name%.cpp}.o"
    clang++ "${flags[@]}" "${includes[@]}" -c "$source" -o "$object"
    objects+=("$object")
done
clang++ "${objects[@]}" -o "$out/preview"

"$out/preview" "$out" "" home plot sys imu ctrl log
DISPLAY_PREVIEW_MANUAL=1 "$out/preview" "$out" _manual ctrl
python3 "$tool/to_png.py" "$out" "$repo/docs/display-pages.png"
echo "Pages in $out, sheet in $repo/docs/display-pages.png"
