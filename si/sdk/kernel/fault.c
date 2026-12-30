#include "kernel/fault.h"
#include "driver/p33.h"
#include "kernel/interrupt.h"

/* A failed assertion leaves the CPU in the interrupt lock on this board. */
_Noreturn void cpu_assert_debug(void)
{
    local_irq_disable();
    for (;;) {
    }
}

/* Each failure has a hook of its own. All of them ask the PMU for a reset. */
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
