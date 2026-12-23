#pragma once
#include "FreeRTOS.h"
static inline unsigned ulTaskNotifyTake(int c, unsigned t) { (void)c; shim_wait(t); return 0; }
static inline void xTaskNotifyGive(TaskHandle_t h) { (void)h; }
static inline void vTaskDelay(unsigned t) { shim_wait(t); }
static inline int xTaskCreatePinnedToCore(void (*f)(void *), const char *n, int st, void *a, int p, TaskHandle_t *h, int c) {
    (void)f, (void)n, (void)st, (void)a, (void)p, (void)c;
    if (h) *h = (void *)1;
    return pdPASS;
}
