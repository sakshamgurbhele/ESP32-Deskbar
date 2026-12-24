#!/bin/sh
# Build and run the firmware's tests on this Mac (no bar needed).
set -e
cd "$(dirname "$0")/.."
J="${IDF_PATH:-$HOME/esp/esp-idf-v5.4}/components/json/cJSON"
JPG=managed_components/espressif__esp_jpeg/tjpgd
mkdir -p build-host
python3 tests/make_pics.py build-host/pics
python3 tests/make_msg.py build-host/pics
cc -std=gnu17 -O1 -g -fsanitize=address -Itests/shim -I$JPG -c $JPG/tjpgd.c -o build-host/tjpgd.o
build() {
  out=$1; shift
  cc -std=gnu17 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-deprecated-declarations -Wno-gnu \
     -fsanitize=address,undefined -Itests/shim -Imain -I$JPG -I"$J" "$@" "$J/cJSON.c" -lm -o "build-host/$out"
  echo "== $out"
  "./build-host/$out" build-host/pics
}
build host_test tests/host_test.c main/text.c main/webform.c main/spectrum.c main/orient.c main/feeds.c main/ical.c main/tz.c \
                main/focus.c main/prefs.c main/screens.c main/rules.c main/claude.c main/critter.c main/tilt.c main/cat.c main/gfx.c
build sched_test tests/sched_test.c main/prefs.c main/feeds.c main/ical.c main/tz.c main/text.c main/picture.c build-host/tjpgd.o -lz
build picture_test tests/picture_test.c main/picture.c build-host/tjpgd.o -lz
build cast_test tests/cast_test.c main/text.c
build web_test tests/web_test.c main/webapi.c main/webform.c main/focus.c main/prefs.c main/screens.c main/rules.c main/claude.c main/critter.c main/tilt.c main/cat.c main/gfx.c main/tz.c main/text.c
echo '== claude_light_test'
/usr/bin/python3 -I tests/claude_light_test.py
