#include "reconstruction/literals.h"
#include "reconstruction/ram.h"
#include "system/context.h"
#include "system/heap.h"
#include "system/mailbox.h"
#include "system/semaphore.h"
#include "system/task_config.h"
#include "usb/mass.h"
#include "usb/media.h"

void mass_wake(UsbDevice *device)
{
    /* The wake callback passes the device as an extra argument. The count
     * stays at one, so only the command word reaches the worker queue. */
    task_post_user(usb_msd_name, 1, (uint32_t)MASS_COMMAND, (uintptr_t)device);
}

void mass_shutdown(void)
{
    mass_lock_destroy();
    Semaphore *stopped = heap_zero(sizeof *stopped);
    semaphore_create(stopped, 0);
    task_post_user(usb_msd_name, 2, (uint32_t)MASS_STOP, (uintptr_t)stopped);
    semaphore_wait(stopped, 0);
    free(stopped);
    task_terminate(usb_msd_name);
}

/* The mass-storage task enters the kernel through short RAM branches. */
KERNEL_RAM(mailbox_receive) MessageResult mass_wait(Message *message)
{
    return mailbox_receive(message);
}

KERNEL_RAM(queue_destroy) void mass_lock_destroy(void)
{
    queue_destroy(&controller.mass_lock);
}
