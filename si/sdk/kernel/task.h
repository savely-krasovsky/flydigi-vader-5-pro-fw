#ifndef SI_TASK_H
#define SI_TASK_H

#include "system/os/FreeRTOS/FreeRTOS.h"
#include <stdint.h>

/* Soundbox supplies FreeRTOS.h with the port types but omits its task.h. */
typedef void *TaskHandle_t;

BaseType_t xTaskCreate(TaskFunction_t entry, const char *name, uint16_t words, void *arg,
                       UBaseType_t priority, TaskHandle_t *handle);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
TaskHandle_t xTaskGetHandle(const char *name);
char *pcTaskGetName(TaskHandle_t handle);
void *uxTaskStack(TaskHandle_t handle);
void vTaskDelete(TaskHandle_t handle);
void vTaskDelay(TickType_t ticks);

#endif
