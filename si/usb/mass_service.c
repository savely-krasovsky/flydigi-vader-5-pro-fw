#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "system/context.h"
#include "system/heap.h"
#include "system/mutex.h"
#include "system/semaphore.h"
#include "system/task_config.h"
#include "usb/mass.h"
#include "usb/media.h"

/* Worker startup shares the OTG dispatcher section. Shutdown waits
 * for the worker to acknowledge a stop request. */
#pragma code_seg(".text.usb_disable")

bool mass_launch(void)
{
    unsigned notified = mass_notify(mass_wake);
    controller.mass_running = 1;
    mutex_create(&controller.mass_lock);
    task_launch(mass_task, catalog.usb_msd_name);

    /* HID-only mode still starts the worker. Report whether the storage
     * interface accepted its wake callback. */
    bool attached = false;
    if (notified)
        attached = true;
    return attached;
}

#pragma code_seg()

int mass_shutdown(void)
{
    mass_lock_destroy();
    Semaphore *stopped = heap_zero(sizeof *stopped);
    semaphore_create(stopped, 0);
    task_post_user(usb_msd_name, 2, (uint32_t)MASS_STOP, (uintptr_t)stopped);
    semaphore_wait(stopped, 0);
    free(stopped);
    int result = task_terminate(usb_msd_name);
    return result;
}

KERNEL_RAM(core) void mass_lock_destroy(void)
{
    queue_destroy(&controller.mass_lock);
}
