#include "system/interrupt.h"

/* The mask is shared by tasks and interrupts. Only the outermost unlock
 * re-enables delivery. The two builtins emit the PI32v2 CLI and STI. */
static volatile unsigned lock_depth;

void interrupt_lock(void)
{
    __builtin_pi32v2_cli();
    lock_depth++;
}

void interrupt_unlock(void)
{
    if (--lock_depth == 0)
        __builtin_pi32v2_sti();
}
