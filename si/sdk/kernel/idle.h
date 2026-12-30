#ifndef SI_IDLE_H
#define SI_IDLE_H

#include "system/os/FreeRTOS/FreeRTOS.h"

typedef enum { eAbortSleep, eStandardSleep, eNoTasksWaitingTimeout } eSleepModeStatus;

void vApplicationIdleHook(void);
uint32_t idle_ticks(void);
eSleepModeStatus eTaskConfirmSleepModeStatus(void);
TickType_t xGetExpectedIdleTime(void);
void vTaskStepTick(TickType_t ticks);
void vTaskStartScheduler(void);

#endif
