#include "fetch.h"

#include <string.h>
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"

static const char *TAG = "fetch";

#define MAX_HOPS 4

int fetch_https(const char *url, char *out, int out_max, int *out_len) {
    if (out_len) *out_len = 0;
    if (out_max < 1) return -3;
    out[0] = 0;
    if (strncmp(url, "https://", 8)) return -2;
    esp_http_client_config_t c = {
        .url = url,
        .timeout_ms = 12000,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "Deskbar/1",
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    int code = -1, total = 0;
    for (int hop = 0; hop < MAX_HOPS; hop++) {
        code = -1;
        esp_err_t err = esp_http_client_open(h, 0);
        if (err != ESP_OK || esp_http_client_fetch_headers(h) < 0) {
            ESP_LOGW(TAG, "couldn't connect (%s)", esp_err_to_name(err));
            break;
        }
        code = esp_http_client_get_status_code(h);
        if (code != 301 && code != 302 && code != 303 && code != 307 && code != 308) break;
        if (esp_http_client_set_redirection(h) != ESP_OK) break;
        // never follow a redirect down to plain http
        if (esp_http_client_get_transport_type(h) != HTTP_TRANSPORT_OVER_SSL) {
            code = -2;
            break;
        }
        esp_http_client_close(h);
    }
    if (code == 200) {
        int r = 0;
        while (total < out_max - 1 && (r = esp_http_client_read(h, out + total, out_max - 1 - total)) > 0) total += r;
        if (r < 0) code = -1;
        else if (!esp_http_client_is_complete_data_received(h)) code = total >= out_max - 1 ? -3 : -1;
    }
    out[total] = 0;
    if (out_len) *out_len = total;
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return code;
}
