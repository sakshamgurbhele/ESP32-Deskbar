// Mac stand-ins for the few FreeRTOS calls the tested files make (tests only)
#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define portMAX_DELAY 0xffffffffu
#define pdMS_TO_TICKS(x) (x)
typedef int BaseType_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define taskENTER_CRITICAL(m) assert((*(m))++ == 0)
#define taskEXIT_CRITICAL(m) assert(--(*(m)) == 0)
typedef void *TaskHandle_t;
typedef int *SemaphoreHandle_t;
void shim_wait(unsigned ms);  // the test decides what happens while a task sleeps
