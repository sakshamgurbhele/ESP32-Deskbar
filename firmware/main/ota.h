// Writing a new build into the spare app slot. Shared by updates over Wi-Fi
// (net.c) and the USB test command (console.c), so both run the same checks.
#pragma once

#include <stdint.h>

// Fills buf with up to n bytes of the image; returns how many, or <= 0 on error.
typedef int (*ota_read_fn)(void *ctx, uint8_t *buf, int n);

// Reads exactly size bytes, writes them to the spare slot, and checks the
// SHA-256 (64 hex digits), the image itself and that it is a Deskbar build.
// On success the next restart boots it and returns NULL; otherwise it returns
// why not ("download", "bad_download", "bad_image", "not_deskbar", "flash",
// "too_big", "no_memory") and nothing changes.
const char *ota_write(int size, const char *sha256_hex, ota_read_fn read, void *ctx, volatile int *percent);
