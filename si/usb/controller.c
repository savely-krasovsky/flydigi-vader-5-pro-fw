#include "usb/controller.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "usb/endpoint.h"

enum { READ = 1u << 14, ACK = 1u << 15, RETRIES = 20000 };

void usb_write_tx_csr(unsigned endpoint, unsigned value)
{
    critical_enter();
    usb_select(endpoint);
    usb_write(USB_TXCSR_L, (uint8_t)value);
    usb_write(USB_TXCSR_H, value >> 8);
    interrupt_unlock();
}

/* Keep the indirect register and receive DMA operations in one code
 * section so the controller's internal calls retain their short reach. */
#pragma code_seg(".text")

void usb_write(unsigned reg, unsigned value)
{
    if (!(USB_CONTROL & USB_RELEASE_RESET))
        return;
    USB_CONTROL1 = (uint16_t)(reg << 8) | (uint8_t)value;
    __builtin_pi32v2_csync();
    unsigned retries = RETRIES;
    while (!(USB_CONTROL1 & ACK))
        if (!retries--)
            return;
}

void usb_select(unsigned endpoint)
{
    usb_write(USB_INDEX, endpoint);
}

unsigned usb_read(unsigned reg)
{
    if (!(USB_CONTROL & USB_RELEASE_RESET))
        return 0;
    USB_CONTROL1 = READ | (uint16_t)(reg << 8);
    __builtin_pi32v2_csync();
    unsigned retries = RETRIES;
    while (!(USB_CONTROL1 & ACK))
        if (!retries--)
            return 0;
    return (uint8_t)USB_CONTROL1;
}

unsigned usb_rx_status(unsigned endpoint)
{
    critical_enter();
    usb_select(endpoint);
    unsigned low = usb_read(USB_RXCSR_L);
    unsigned high = usb_read(USB_RXCSR_H);
    unsigned status = low | (high << 8);
    interrupt_unlock();
    return status;
}

void usb_assign_rx(unsigned port, unsigned endpoint, uint8_t *buffer)
{
    UsbEndpoints *endpoints = controller.endpoints[port];
    if (!endpoints)
        return;
    if (!endpoint) {
        USB_CONTROL_ADDRESS = (uintptr_t)buffer;
        endpoints->control = buffer;
    } else {
        USB_DMA[endpoint - 1].rx = (uintptr_t)buffer;
        endpoints->rx[endpoint - 1] = (uintptr_t)buffer;
    }
}

uint8_t *usb_take_rx(unsigned endpoint)
{
    UsbEndpoints *endpoints = controller.endpoints[0];
    if (!endpoints)
        return NULL;
    if (!endpoint)
        return endpoints->control;
    unsigned slot = endpoint - 1;
    uintptr_t first = endpoints->rx_bank[slot];
    uintptr_t active = endpoints->rx[slot];
    if (!first)
        return (uint8_t *)active;

    /* The bank pair owns the returned address. Any assignment other
     * than the first bank selects the second, including a cleared DMA
     * address. Rearm the other bank before returning the completed one. */
    if (active == first) {
        usb_assign_rx(0, endpoint, (uint8_t *)(first + USB_DMA_STRIDE));
        return (uint8_t *)controller.endpoints[0]->rx_bank[slot];
    }
    usb_assign_rx(0, endpoint, (uint8_t *)first);
    return (uint8_t *)(controller.endpoints[0]->rx_bank[slot] + USB_DMA_STRIDE);
}

void usb_write_rx_csr(unsigned endpoint, unsigned value)
{
    critical_enter();
    usb_select(endpoint);
    usb_write(USB_RXCSR_L, (uint8_t)value);
    usb_write(USB_RXCSR_H, value >> 8);
    interrupt_unlock();
}

#pragma code_seg()

/* Read the latched events before sampling the interrupt enable masks. */
UsbInterrupts usb_pending_events(void)
{
    UsbInterrupts flags;
    critical_enter();
    flags.bus = usb_read(USB_INTRUSB);
    flags.tx = usb_read(USB_INTRTX);
    flags.tx |= usb_read(USB_INTRTX + 1) << 8;
    flags.rx = usb_read(USB_INTRRX);
    flags.rx |= usb_read(USB_INTRRX + 1) << 8;
    interrupt_unlock();
    return flags;
}
