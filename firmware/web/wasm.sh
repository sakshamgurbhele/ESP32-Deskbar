#!/bin/sh
# The bar's drawing code for the browser: writes web/out/sim.wasm. Needs a clang that knows
# wasm32 and wasm-ld or rust-lld (a Rust toolchain has one); only when the drawing changed.
#   sh web/wasm.sh        twice as sharp as the bar: the control centre and the website
#   sh web/wasm.sh 3      three times, into web/out/sim3.wasm: the website on large screens
#   sh web/wasm.sh 4      four or six times: the website's film
set -e
cd "$(dirname "$0")/.."
LD=$(command -v wasm-ld || find "$HOME/.rustup" "$HOME/.cargo" -name rust-lld -type f 2>/dev/null | head -1)
[ -n "$LD" ] || { echo "no wasm linker"; exit 1; }
GS=${1:-2}; OUT=web/out; O=$OUT/o$GS; TO=$OUT/sim.wasm; MEM=16777216
[ "$GS" = 2 ] || { TO=$OUT/sim$GS.wasm; MEM=67108864; }
[ "$GS" -lt 5 ] || MEM=134217728
mkdir -p $O; rm -f $O/*.o
CC="${WASM_CC:-xcrun clang}"
FLAGS="--target=wasm32-unknown-unknown -std=gnu17 -O3 -ffast-math -fno-math-errno -ffreestanding -fno-builtin-printf -nostdlib -ffunction-sections -fdata-sections -mbulk-memory -mnontrapping-fptoint -DGS=$GS -Iweb/libc -Imain -Wall -Wno-unused-function -Wno-missing-field-initializers -Wno-unterminated-string-initialization"
for f in web/sim web/libc/libc main/prefs main/screens main/rules main/claude main/critter main/tilt main/cat main/gfx main/focus main/tz main/text main/qrcodegen; do
  $CC $FLAGS -c $f.c -o $O/$(basename $f).o &
done
wait
case "$LD" in *rust-lld) LD="$LD -flavor wasm" ;; esac
$LD --no-entry --gc-sections --strip-all --initial-memory=$MEM --max-memory=268435456 -z stack-size=262144 --stack-first $O/*.o -o $TO
ls -l $TO | awk '{print $5, "bytes"}'
