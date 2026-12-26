#include "system/context.h"
#include "system/mailbox.h"
#include "reconstruction/ram.h"
#include "usb/mass.h"
#include "usb/media.h"

/* The mass-storage task enters the kernel through short RAM branches. */
KERNEL_RAM(mailbox_receive) MessageResult mass_wait(Message *message)
{
    return mailbox_receive(message);
}

KERNEL_RAM(queue_destroy) void mass_lock_destroy(void)
{
    queue_destroy(&controller.mass_lock);
}
