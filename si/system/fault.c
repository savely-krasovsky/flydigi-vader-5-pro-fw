#include "system/fault.h"
#include "system/interrupt.h"

void cpu_assert_debug(void)
{
    interrupt_lock();
    for (;;) {
    }
}
