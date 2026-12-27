#include "system/assert.h"
#include "system/interrupt.h"

/* BR23 controller libraries also consult this board setting. An
 * assertion leaves the CPU in the interrupt lock on this board. */
const int config_asser = 1;

/* BR23 places this assertion handler in the default text section between
 * the USB setup and reset registration calls. HID setup calls all three
 * with the short branch form. */
#pragma code_seg(".text")

_Noreturn void cpu_assert_debug(void)
{
    interrupt_lock();
    for (;;) {
    }
}

#pragma code_seg()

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
