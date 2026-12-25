#include "system/fault.h"
#include "system/interrupt.h"

void fault_stop(void)
{
    interrupt_lock();
    for (;;) {
    }
}
