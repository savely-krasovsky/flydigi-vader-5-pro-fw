#include "reconstruction/literals.h"
#include "system/task_config.h"
#include "usb/mass.h"
#include "usb/media.h"

void mass_wake(UsbDevice *device)
{
    /* The wake callback passes the device as an extra argument. The count
     * stays at one, so only the command word reaches the worker queue. */
    task_post_user(usb_msd_name, 1, (uint32_t)MASS_COMMAND, (uintptr_t)device);
}
