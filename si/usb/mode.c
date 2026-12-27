#include "usb/bus.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "reconstruction/ram.h"
#include "system/task.h"
#include "usb/controller.h"
#include "usb/interface.h"
#include "usb/mass.h"

enum {
    USB_IO_ENABLE = 1u << 12,
    USB_GPIO = 1u << 11,
    DP_PULLUP = 1u << 6,
    DM_PULLDOWN = 1u << 5,
    PULLDOWNS = 3u << 4,
    PULLUPS = 3u << 6,
    USB_DEVICE_ENABLE = 0x3c,
    USB_HIGH_SPEED_ENABLE = 1u << 6
};

static uint8_t control_dma[USB_DMA_STRIDE];

#pragma code_seg(".text.mass_start")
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

    task_delay(15);
    gpio_digital(dm, true);
    gpio_digital(dp, true);
    mass_stop();
    usb_disable_tx(-1);
    usb_disable_rx(-1);
    gpio_digital(dm, true);
    gpio_digital(dp, true);
    USB_IO &= ~DM_PULLDOWN;
    USB_IO &= ~PULLUPS;
    USB_CONTROL |= USB_PHY_ON | (1u << 9);
    USB_CONTROL &= ~USB_CONNECT;
    usb_release_port(&controller.usb_port_state, port);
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
    usb_prepare_port(&controller.usb_port_state, port);
    gpio_digital(USB_DM + 2 * port, true);
    gpio_digital(USB_DP + 2 * port, true);
    USB_IO &= ~USB_GPIO;
    USB_IO |= USB_IO_ENABLE;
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
    usb_assign_rx(port, 0, control_dma);
    usb_assign_rx(port, 1, control_dma);
    usb_assign_rx(port, 2, control_dma);
    usb_assign_rx(port, 3, control_dma);
    usb_assign_rx(port, 4, control_dma);
    usb_enable_events(7);
    usb_enable_tx(0);
    usb_enable_rx(0);
    controller.usb_idle = 0;
    interrupt_register(IRQ_USB, 3, usb_irq);
    if (controller.usb)
        controller.usb->device.setup = usb_standard;
}
#pragma code_seg()
