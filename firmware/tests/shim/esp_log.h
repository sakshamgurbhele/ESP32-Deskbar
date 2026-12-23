#pragma once
#include <stdio.h>
extern int shim_verbose;
#define ESP_LOG_(t, f, ...) do { if (shim_verbose) printf("  [%s] " f "\n", t, ##__VA_ARGS__); } while (0)
#define ESP_LOGI(t, f, ...) ESP_LOG_(t, f, ##__VA_ARGS__)
#define ESP_LOGW(t, f, ...) ESP_LOG_(t, f, ##__VA_ARGS__)
#define ESP_LOGE(t, f, ...) ESP_LOG_(t, f, ##__VA_ARGS__)
