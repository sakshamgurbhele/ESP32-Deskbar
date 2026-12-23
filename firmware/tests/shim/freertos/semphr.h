#pragma once
#include "FreeRTOS.h"
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { return calloc(1, sizeof(int)); }
static inline int xSemaphoreTake(SemaphoreHandle_t s, unsigned t) { (void)t; assert(*s == 0 && "taken twice"); *s = 1; return pdTRUE; }
static inline int xSemaphoreGive(SemaphoreHandle_t s) { assert(*s == 1); *s = 0; return pdTRUE; }
