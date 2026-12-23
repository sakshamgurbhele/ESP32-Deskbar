#pragma once
#include "FreeRTOS.h"
typedef struct { int n; size_t sz; unsigned char d[16][32]; } *QueueHandle_t;
static inline QueueHandle_t xQueueCreate(int n, size_t sz) { (void)n; QueueHandle_t q = calloc(1, sizeof(*q)); q->sz = sz; return q; }
static inline int xQueueSend(QueueHandle_t q, const void *v, unsigned t) { (void)t; if (q->n >= 16) return pdFALSE; memcpy(q->d[q->n++], v, q->sz); return pdTRUE; }
static inline int xQueueReceive(QueueHandle_t q, void *v, unsigned t) { (void)t; if (!q->n) return pdFALSE; memcpy(v, q->d[0], q->sz); memmove(q->d[0], q->d[1], sizeof(q->d[0]) * --q->n); return pdTRUE; }
static inline int xQueuePeek(QueueHandle_t q, void *v, unsigned t) { (void)t; if (!q->n) return pdFALSE; memcpy(v, q->d[0], q->sz); return pdTRUE; }
static inline void xQueueReset(QueueHandle_t q) { q->n = 0; }
