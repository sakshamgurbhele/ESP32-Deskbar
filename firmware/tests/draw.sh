#!/bin/sh
# Draw every screen on this Mac: tests/draw.sh <output folder> <folder with downloads>
set -e
cd "$(dirname "$0")/.."
J="${IDF_PATH:-$HOME/esp/esp-idf-v5.4}/components/json/cJSON"
JPG=managed_components/espressif__esp_jpeg/tjpgd
mkdir -p build-host "$1"
python3 tests/make_pics.py build-host/pics
cc -std=gnu17 -O2 -g -fsanitize=address,undefined -Wall -Wextra -Wno-missing-field-initializers -Wno-deprecated-declarations -Itests/shim -Imain -I$JPG -I"$J" \
  tests/draw.c main/prefs.c main/screens.c main/rules.c main/claude.c main/critter.c main/tilt.c main/cat.c main/gfx.c main/focus.c main/feeds.c main/tz.c main/text.c main/picture.c $JPG/tjpgd.c "$J/cJSON.c" -lm -lz -o build-host/draw
./build-host/draw "$1" "$2"
