#!/bin/sh
# A pretend bar on this Mac for working on the control centre: sh tests/fakebar.sh [port]
set -e
cd "$(dirname "$0")/.."
J="${IDF_PATH:-$HOME/esp/esp-idf-v5.4}/components/json/cJSON"
mkdir -p build-host web/out
for f in index.html sim.wasm; do [ -f web/out/$f ] || gunzip -c main/www/$f.gz > web/out/$f; done   # a fresh clone
cc -std=gnu17 -O2 -w -Itests/shim -Imain -I"$J" tests/fakebar.c main/webapi.c main/webform.c main/focus.c main/prefs.c main/screens.c main/rules.c main/claude.c \
   main/critter.c main/tilt.c main/cat.c main/gfx.c main/tz.c main/text.c "$J/cJSON.c" -lm -o build-host/fakebar
exec ./build-host/fakebar "${1:-8790}"
