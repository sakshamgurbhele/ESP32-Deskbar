#include "ota.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "mbedtls/sha256.h"

static const char *TAG = "ota";

const char *ota_write(int size, const char *want_sha, ota_read_fn read, void *ctx, volatile int *percent) {
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part || size < 64 * 1024 || size > (int)part->size) return "too_big";
    uint8_t *buf = malloc(4096);
    if (!buf) return "no_memory";
    ESP_LOGI(TAG, "writing %d bytes into %s", size, part->label);

    const char *why = NULL;
    esp_ota_handle_t ota = 0;
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    int total = 0;
    if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK) {  // erases as it goes
        why = "flash";
        goto out;
    }
    while (total < size) {
        int want = size - total < 4096 ? size - total : 4096;
        int r = read(ctx, buf, want);
        if (r <= 0) {
            why = "download";
            goto out;
        }
        mbedtls_sha256_update(&sha, buf, r);
        if (esp_ota_write(ota, buf, r) != ESP_OK) {
            why = "flash";
            goto out;
        }
        total += r;
        if (percent) *percent = (int)(total * 100LL / size);
    }

    uint8_t digest[32];
    char got[65];
    mbedtls_sha256_finish(&sha, digest);
    for (int i = 0; i < 32; i++) sprintf(got + i * 2, "%02x", digest[i]);
    if (strcmp(got, want_sha)) {
        why = "bad_download";
        goto out;
    }
    esp_err_t err = esp_ota_end(ota);  // checks the image's own checksum and layout
    ota = 0;
    if (err != ESP_OK) {
        why = "bad_image";
        goto out;
    }
    esp_app_desc_t d;
    if (esp_ota_get_partition_description(part, &d) != ESP_OK || strcmp(d.project_name, "deskbar")) {
        why = "not_deskbar";
        goto out;
    }
    if (esp_ota_set_boot_partition(part) != ESP_OK) {
        why = "flash";
        goto out;
    }
    ESP_LOGI(TAG, "build %s is in %s and boots next", d.version, part->label);

out:
    if (ota) esp_ota_abort(ota);
    mbedtls_sha256_free(&sha);
    free(buf);
    if (why) ESP_LOGW(TAG, "not installed: %s (%d of %d bytes)", why, total, size);
    return why;
}
