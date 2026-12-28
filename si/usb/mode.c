#include "usb/mode.h"
#include "base/state.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "kernel/sleep.h"
#include "kernel/task.h"
#include "usb/bus.h"
#include "usb/controller.h"
#include "usb/endpoint_config.h"
#include "usb/interface.h"
#include "usb/irq.h"
#include "usb/mass.h"
#include "usb/standard.h"
#include "usb/usb_state.h"

MODULE_STATE UsbPort usb_port_state;

enum {
    USB_IO_ENABLE = 1u << 12,
    USB_GPIO = 1u << 11,
    DP_PULLUP = 1u << 6,
    DM_PULLDOWN = 1u << 5,
    PULLDOWNS = 3u << 4,
    PULLUPS = 3u << 6,
    USB_DEVICE_ENABLE = 0x3c,
    USB_HIGH_SPEED_ENABLE = 1u << 6,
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

    task_delay(DISCONNECT_TICKS);
    gpio_digital(dm, true);
    gpio_digital(dp, true);
    mass_stop();
    usb_disable_tx(-1);
    usb_disable_rx(-1);
    gpio_digital(dm, true);
    gpio_digital(dp, true);
    USB_IO &= ~DM_PULLDOWN;
    USB_IO &= ~PULLUPS;
    /* The meaning of bit 9 is unknown. */
    USB_CONTROL |= USB_PHY_ON | (1u << 9);
    USB_CONTROL &= ~USB_CONNECT;
    usb_release_port(&usb_port_state, port);
}

static void select_classes(uint8_t port, unsigned classes)
{
    unsigned slot = 0;
    usb_set_part(port, USB_INTERFACES, NULL);
    if (classes & USB_MASS_STORAGE) {
        mass_start();
        usb_set_part(port, slot++, mass_configure);
    }
    if (classes & USB_HID)
        usb_set_part(port, slot, hid_configure);
}

void usb_mode(uint8_t port, unsigned classes)
{
    if (!classes) {
        disconnect(port);
        return;
    }
    select_classes(port, classes);
    usb_prepare_port(&usb_port_state, port);
    gpio_digital(USB_DM + 2 * port, true);
    gpio_digital(USB_DP + 2 * port, true);
    USB_IO &= ~USB_GPIO;
    USB_IO |= USB_IO_ENABLE;
    /* The meaning of these bits is unknown. */
    USB_CONTROL &= ~0x4034u;
    USB_CONTROL1 = 0;
    USB_CONTROL |= USB_PHY_ON;
    USB_IO &= ~PULLDOWNS;
    USB_IO &= ~PULLUPS;
    USB_IO |= DP_PULLUP;
    USB_CONTROL |= USB_DEVICE_ENABLE;
    usb_write_power(USB_HIGH_SPEED_ENABLE);
    usb_enable_events(0);
    usb_disable_tx(-1);
    usb_disable_rx(-1);
    USB_CONTROL |= USB_CONNECT;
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

static uint8_t usb_is_idle(void)
{
    return usb_state.idle;
}

static const char usb_name[] = "usb";
REGISTER_LP_TARGET(usb_idle_target) = {usb_name, usb_is_idle};
