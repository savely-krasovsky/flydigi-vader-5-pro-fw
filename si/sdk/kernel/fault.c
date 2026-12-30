#include "kernel/fault.h"
#include "driver/cpu/br23/asm/power_interface.h"

/* Each failure has a hook of its own. All of them ask the PMU for a reset. */
void wake_pin_fault(void)
{
    p33_soft_reset();
}

void buffer_fault(void)
{
    p33_soft_reset();
}

void memory_layout_fault(void)
{
    p33_soft_reset();
}

void page_map_fault(void)
{
    p33_soft_reset();
}

void page_release_fault(void)
{
    p33_soft_reset();
}

void allocation_fault(void)
{
    p33_soft_reset();
}

void stack_fault(void)
{
    p33_soft_reset();
}
