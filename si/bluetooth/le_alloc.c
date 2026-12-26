#include "bluetooth/le_service.h"
#include "system/fault.h"
#include "system/heap.h"
#include "system/trace.h"
#include <string.h>

/* The low-level allocator zeroes every object. The link layer also
 * checks the returned pointer before exposing it to its clients. */
void *le_allocate(unsigned size)
{
    void *data = malloc(size);
    if (!data) {
        trace_caller();
        cpu_assert_debug();
        for (;;) {
        }
    }
    memset(data, 0, size);
    return data;
}

void *le_alloc_checked(unsigned size)
{
    void *memory = le_allocate(size);
    if (!memory) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return memory;
}
