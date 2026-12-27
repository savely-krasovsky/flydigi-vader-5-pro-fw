#include "system/context.h"
#include "system/mailbox.h"

/* The application and USB storage workers enter through this RAM
 * branch. Other workers use task_wait at the end of the kernel. */
KERNEL_RAM(core) MessageResult application_wait(void *message)
{
    return mailbox_receive(message);
}
