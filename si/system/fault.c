#include "system/fault.h"
#include "system/interrupt.h"
#include "driver/p33.h"

void cpu_assert_debug(void)
{
    interrupt_lock();
    for (;;) {
    }
}

/* The kernel provides a separate hook for each memory failure. On this
 * board each hook requests a warm reset through the P33 power controller. */
void memory_layout_fault(void)
{
    p33_reset();
}

void page_map_fault(void)
{
    p33_reset();
}

void page_release_fault(void)
{
    p33_reset();
}

void allocation_fault(void)
{
    p33_reset();
}

void stack_fault(void)
{
    p33_reset();
}
