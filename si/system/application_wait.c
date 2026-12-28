#include "system/context.h"
#include "system/mailbox.h"

KERNEL_RAM(core) MessageResult application_wait(void *message)
{
    return mailbox_receive(message);
}
