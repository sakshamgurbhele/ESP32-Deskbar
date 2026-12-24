idf_component_register(
    SRCS "main.c" "board.c" "net.c" "settings.c" "sched.c" "fetch.c" "feeds.c" "ical.c" "tz.c" "cast.c" "focus.c"
         "screens.c" "rules.c" "claude.c" "claude_net.c" "critter.c" "tilt.c" "picture.c" "cat.c" "gfx.c" "qrcodegen.c" "text.c" "console.c" "webform.c" "ota.c" "spectrum.c" "mic.c" "orient.c"
         "prefs.c" "webapi.c" "web.c"
    INCLUDE_DIRS "."
    EMBED_FILES "fonts/Montserrat-Medium.ttf" "fonts/Montserrat-Bold.ttf" "www/index.html.gz" "www/sim.wasm.gz" "www/icon.png"  # www/ is made from web/ by web/build.mjs
    REQUIRES esp_lcd esp_driver_spi esp_driver_i2c esp_driver_gpio esp_driver_ledc esp_adc
             esp_wifi esp_netif esp_event nvs_flash esp_http_client esp_http_server json esp_timer
             esp_driver_usb_serial_jtag esp_driver_i2s mbedtls app_update esp_app_format esp_jpeg)
set_source_files_properties(gfx.c cat.c critter.c screens.c picture.c board.c PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math")
# names from the internet are cut to fit their boxes on purpose
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-format-truncation)
