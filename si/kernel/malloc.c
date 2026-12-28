#include "kernel/heap.h"
#include "kernel/trace.h"

void *malloc(size_t bytes)
{
    trace_caller();
    void *memory = heap_allocate(bytes);
    return memory;
}
