#ifndef SI_HEAP_H
#define SI_HEAP_H

#include <stddef.h>
#include <stdint.h>

void *heap_allocate(size_t bytes);
void heap_release(void *allocation);
void *heap_zero(size_t bytes);
void *malloc(size_t bytes);
void free(void *allocation);

#endif
