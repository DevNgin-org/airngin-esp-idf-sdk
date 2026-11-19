#pragma once
#include "FreeRTOS.h"
typedef void *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
void vTaskDelay(unsigned ticks);   /* defined by the test */
BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, unsigned prio, TaskHandle_t *out);
void vTaskDelete(TaskHandle_t t);
void vTaskSuspend(TaskHandle_t t);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
