#ifndef SI_QUEUE_TYPES_H
#define SI_QUEUE_TYPES_H

#include "system/os/FreeRTOS/FreeRTOS.h"

typedef StaticQueue_t Queue;
_Static_assert(sizeof(Queue) == 80 && _Alignof(Queue) == 4, "BR23 static queues");

typedef enum { WAIT_OK, WAIT_IN_INTERRUPT = 3, WAIT_TIMEOUT = 11 } WaitResult;

#endif
