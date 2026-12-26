#include "usb/bus.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include "system/heap.h"
#include "system/task.h"
#include "usb/controller.h"
#include "usb/interface.h"
#include "usb/mass.h"
#include <string.h>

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

void usb_request_reset(void)
{
    p33_reset();
}

static void release_pin(unsigned pin)
{
    gpio_input(pin);
    gpio_pullup(pin, false);
    gpio_pulldown(pin, false);
    gpio_digital(pin, false);
}

static void disconnect(unsigned port)
{
    unsigned dm = USB_DM + 2 * port, dp = USB_DP + 2 * port;
    release_pin(dm);
    release_pin(dp);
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
    controller.endpoints[port] = NULL;
    controller.usb = NULL;
    if (controller.usb_memory[port]) {
        free(controller.usb_memory[port]);
        controller.usb_memory[port] = NULL;
    }
}

static void prepare(unsigned port, unsigned classes)
{
    unsigned slot = 0;
    usb_set_part(port, USB_INTERFACES, NULL);
    if (classes & USB_MASS_STORAGE) {
        mass_start();
        usb_set_part(port, slot++, mass_configure);
    }
    if (classes & USB_HID)
        usb_set_part(port, slot, hid_configure);
    unsigned first = port * (USB_ENDPOINTS + 1);
    memset(controller.usb_rx + first, 0, sizeof controller.usb_rx);
    memset(controller.usb_tx_done + first, 0, sizeof controller.usb_tx_done);

    if (!controller.usb_memory[port]) {
        controller.usb_memory[port] = heap_zero(sizeof(UsbAllocation));
        if (!controller.usb_memory[port])
            return;
    }

    /* Each stage publishes its buffer before clearing it. Resume from
     * the current allocation and EP0 workspace after the ROM calls. */
    controller.endpoints[port] = &controller.usb_memory[port]->endpoints;
    memset(controller.endpoints[port], 0, sizeof *controller.endpoints[port]);
    controller.usb = &controller.usb_memory[port]->workspace;
    memset(controller.usb, 0, sizeof *controller.usb);
    controller.usb->device.buffer = controller.usb->data;
    controller.usb->device.state = USB_DEFAULT;
    usb_configuration(port, controller.usb->data);
}

void usb_mode(unsigned port, unsigned classes)
{
    if (!classes) {
        disconnect(port);
        return;
    }
    prepare(port, classes);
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
    for (unsigned endpoint = 0; endpoint <= USB_ENDPOINTS; ++endpoint)
        usb_assign_rx(port, endpoint, control_dma);
    usb_enable_events(7);
    usb_enable_tx(0);
    usb_enable_rx(0);
    controller.usb_idle = 0;
    interrupt_register(IRQ_USB, 3, usb_irq);
    if (controller.usb)
        controller.usb->device.setup = usb_standard;
}
