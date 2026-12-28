#include "kernel/context.h"

/* The BR23 port exports an eight-bit CLZ count to the page allocator. */
uint8_t leading_zeros(unsigned value)
{
    return __builtin_pi32v2_clz(value);
}
