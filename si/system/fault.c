#include "system/fault.h"
#include "system/interrupt.h"
#include "driver/p33.h"

void cpu_assert_debug(void)
{
    interrupt_lock();
    for (;;) {
    }
}

/* The wake driver, buffer pool and kernel each have their own failure
 * hooks. All request a warm reset through the P33 power controller. */
void wake_pin_fault(void)
{
    p33_reset();
}

void buffer_fault(void)
{
    p33_reset();
}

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
