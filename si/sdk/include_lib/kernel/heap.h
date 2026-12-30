#ifndef SI_HEAP_H
#define SI_HEAP_H

#include <stddef.h>
#include <stdint.h>

void *pvPortMalloc(size_t bytes);
void vPortFree(void *allocation);

#endif
