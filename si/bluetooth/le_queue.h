#ifndef SI_LE_QUEUE_H
#define SI_LE_QUEUE_H

#include "base/list.h"
#include <stdbool.h>

void *le_dma_alloc(bool transmit, unsigned size);
void le_dma_release(void *data);
void le_queue_push(ListHead *queue, ListHead *entry);
ListHead *le_unlink(ListHead *entry);
ListHead *le_queue_pop(ListHead *queue);
void le_queue_clear(ListHead *queue);
void le_set_flag(volatile unsigned *flag, unsigned value);

#endif
