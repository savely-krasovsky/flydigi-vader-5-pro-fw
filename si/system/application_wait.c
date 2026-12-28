#include "kernel/context.h"
#include "kernel/mailbox.h"

KERNEL_RAM(core) MessageResult application_wait(void *message)
{
    return mailbox_receive(message);
}
