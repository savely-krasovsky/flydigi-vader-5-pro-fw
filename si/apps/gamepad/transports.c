#include "include_lib/btstack/hci.h"
#include "include_lib/btstack/host.h"
#include "driver/usb.h"
#include "apps/gamepad/usb/device.h"

/* USB and Bluetooth do not know each other. Where one of them has to stop
 * the other, it asks here. */
void usb_release_radio(void)
{
    bluetooth_disconnect();
}

void bluetooth_release_usb(void)
{
    usb_disable();
}
