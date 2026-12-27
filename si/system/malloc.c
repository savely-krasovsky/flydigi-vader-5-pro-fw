#include "system/heap.h"
#include "system/trace.h"

void *malloc(size_t bytes)
{
    trace_caller();
    return heap_allocate(bytes);
}
