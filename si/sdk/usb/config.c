#include "usb/config.h"
#include "base/state.h"
#include "driver/usb.h"
#include "kernel/fault.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include "usb/device.h"
#include "usb/endpoint.h"
#include <stddef.h>
#include <string.h>

typedef struct {
    UsbEndpoints endpoints;
    UsbWorkspace workspace;
} UsbAllocation;

_Static_assert(sizeof(UsbAllocation) == 688 && offsetof(UsbAllocation, workspace) == 104,
               "USB port allocation");

MODULE_STATE UsbAllocation *usb_config_var[1];

static UsbCompletion usb_interrupt_rx[1][USB_ENDPOINTS + 1];
static UsbCompletion usb_interrupt_tx[1][USB_ENDPOINTS + 1];

unsigned usb_set_completion(uint8_t port, unsigned endpoint, UsbCompletion handler)
{
    if (endpoint & USB_IN)
        usb_interrupt_tx[port][endpoint & USB_ENDPOINT_MASK] = handler;
    else
        usb_interrupt_rx[port][endpoint] = handler;
    return 0;
}

void usb_isr(uint8_t port)
{
    /* Drain pending stores before reading the controller status. */
    __asm__ volatile("ssync;");
    unsigned bus, tx, rx, bus_enable, tx_enable, rx_enable;
    usb_read_intr(port, &bus, &tx, &rx);
    usb_read_intre(port, &bus_enable, &tx_enable, &rx_enable);
    tx &= tx_enable;
    rx &= rx_enable;
    UsbDevice *device = usb_control_irq(bus & bus_enable, tx);
    for (unsigned ep = 1; ep <= USB_ENDPOINTS; ++ep) {
        if ((tx & (1u << ep)) && usb_interrupt_tx[port][ep])
            usb_interrupt_tx[port][ep](device, ep);
    }
    for (unsigned ep = 1; ep <= USB_ENDPOINTS; ++ep) {
        if ((rx & (1u << ep)) && usb_interrupt_rx[port][ep])
            usb_interrupt_rx[port][ep](device, ep);
    }
    __builtin_pi32v2_csync();
}

static INTERRUPT void usb0_g_isr(void)
{
    usb_isr(0);
}

void usb_g_isr_reg(uint8_t port, uint8_t priority, uint8_t cpu)
{
    (void)port;
    if (cpu)
        cpu_assert_debug();
    interrupt_register(IRQ_USB, priority, usb0_g_isr);
}

unsigned usb_config(uint8_t port)
{
    memset((void *)usb_interrupt_rx[port], 0, sizeof usb_interrupt_rx[port]);
    memset((void *)usb_interrupt_tx[port], 0, sizeof usb_interrupt_tx[port]);
    if (!usb_config_var[port]) {
        usb_config_var[port] = heap_zero(sizeof(UsbAllocation));
        if (!usb_config_var[port])
            return UINT32_MAX;
    }

    /* Either owner may change while the ROM clears the first buffer. */
    usb_var_init(port, &usb_config_var[port]->endpoints);
    usb_setup_init(port, &usb_config_var[port]->workspace);
    return 0;
}

unsigned usb_release(uint8_t port)
{
    usb_var_init(port, NULL);
    usb_setup_init(port, NULL);
    if (usb_config_var[port]) {
        free(usb_config_var[port]);
        usb_config_var[port] = NULL;
    }
    return 0;
}
