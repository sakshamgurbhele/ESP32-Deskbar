#pragma once
#include <sys/time.h>
#define ESP_OK 0
typedef int esp_err_t;
typedef struct { void (*sync_cb)(struct timeval *); const char *server; } esp_sntp_config_t;
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(s) {.server = s}
int esp_netif_sntp_init(const esp_sntp_config_t *c);
