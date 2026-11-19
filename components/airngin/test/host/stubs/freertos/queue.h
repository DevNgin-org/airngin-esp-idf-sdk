#pragma once
#include "FreeRTOS.h"
/* Bounded copy-queue implemented by the test (host_stubs.c). */
typedef struct HostQueue *QueueHandle_t;
QueueHandle_t xQueueCreate(unsigned depth, unsigned item_size);
BaseType_t xQueueSend(QueueHandle_t q, const void *item, unsigned ticks);
BaseType_t xQueueReceive(QueueHandle_t q, void *item, unsigned ticks);
BaseType_t xQueueReset(QueueHandle_t q);
void vQueueDelete(QueueHandle_t q);
