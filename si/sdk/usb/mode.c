#include "usb/mode.h"
#include "base/state.h"
#include "driver/gpio.h"
#include "driver/usb.h"
#include "kernel/sleep.h"
#include "usb/bus.h"
#include "usb/endpoint_config.h"
#include "usb/irq.h"
#include "usb/mass.h"
#include "usb/standard.h"
#include "usb/usb_state.h"
#include "system/os/os_api.h"

MODULE_STATE UsbPort usb_port_state;

enum {
    USB_PRIORITY = 3,
    DISCONNECT_TICKS = 15 /* Long enough for a host to see the lines go away. */
};

static void disconnect(uint8_t port)
{
    unsigned dm = USB_DM + 2 * port, dp = USB_DP + 2 * port;
    gpio_input(dm);
    gpio_pullup(dm, false);
    gpio_pulldown(dm, false);
    gpio_digital(dm, false);

    gpio_input(dp);
    gpio_pullup(dp, false);
    gpio_pulldown(dp, false);
    gpio_digital(dp, false);

    os_time_dly(DISCONNECT_TICKS);
    gpio_digital(dm, true);
    gpio_digital(dp, true);
    mass_stop();
    usb_disable_tx(-1);
    usb_disable_rx(-1);
    gpio_digital(dm, true);
    gpio_digital(dp, true);
    usb_phy_stop();
    usb_release_port(&usb_port_state, port);
}

void usb_mode(uint8_t port, unsigned classes)
{
    if (!classes) {
        disconnect(port);
        return;
    }
    usb_select_classes(port, classes);
    usb_prepare_port(&usb_port_state, port);
    gpio_digital(USB_DM + 2 * port, true);
    gpio_digital(USB_DP + 2 * port, true);
    usb_phy_start();
    /* All DMA channels start on the control endpoint buffer. */
    for (unsigned endpoint = 0; endpoint <= USB_ENDPOINTS; endpoint++)
        usb_assign_rx(port, endpoint, control_dma);
    usb_enable_events(USB_EVENT_SUSPEND | USB_EVENT_RESUME | USB_EVENT_RESET);
    usb_enable_tx(0);
    usb_enable_rx(0);
    usb_state.idle = 0;
    interrupt_register(IRQ_USB, USB_PRIORITY, usb_irq);
    if (usb_state.workspace)
        usb_state.workspace->device.setup = usb_standard;
}

static uint8_t usb_idle(void)
{
    return usb_state.idle;
}

static const char usb_name[] = "usb";
REGISTER_IDLE_TARGET(usb_idle_target) = {usb_name, usb_idle};
