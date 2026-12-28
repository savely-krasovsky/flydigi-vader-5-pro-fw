#include "system/fault.h"
#include "driver/p33.h"
#include "system/interrupt.h"

/* A failed assertion leaves the CPU in the interrupt lock on this board. */
_Noreturn void cpu_assert_debug(void)
{
    interrupt_lock();
    for (;;) {
    }
}

/* The wake driver and kernel each have their own failure
 * hooks. All request a warm reset through the P33 power controller. */
void wake_pin_fault(void)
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
