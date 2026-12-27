#include "reconstruction/literals.h"
#include "reconstruction/ram.h"
#include "system/context.h"
#include "system/heap.h"
#include "system/semaphore.h"
#include "system/task_config.h"
#include "usb/mass.h"
#include "usb/media.h"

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
