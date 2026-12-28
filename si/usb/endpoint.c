#include "usb/endpoint.h"
#include "driver/br23.h"
#include "kernel/interrupt.h"
#include "kernel/tick.h"
#include "system/cable.h"
#include "system/pacing.h"
#include "usb/controller.h"
#include "usb/usb_state.h"
#include <stdbool.h>
#include <string.h>

enum { PACKET_READY = 1, FIFO_BUSY = 2, UNDERRUN = 4 };

void usb_send_report(const uint8_t *buffer, uint8_t length)
{
    if (pacing_state()->paused == 1)
        return;
    if (cable_state()->linked & 1)
        usb_send(buffer, length);
}

static inline uint8_t *tx_buffer(void)
{
    UsbEndpoints *endpoints = usb_state.endpoints[0];
    return endpoints ? (uint8_t *)endpoints->tx[0] : NULL;
}

static inline unsigned tx_capacity(void)
{
    UsbEndpoints *endpoints = usb_state.endpoints[0];
    return endpoints ? endpoints->tx_size[0] : 0;
}

static unsigned usb_tx_status(void)
{
    critical_enter();
    usb_select(USB_REPORT_IN);
    unsigned status = usb_read(USB_TXCSR_L);
    status |= usb_read(USB_TXCSR_H) << 8;
    interrupt_unlock();
    return status;
}

unsigned usb_send(const uint8_t *buffer, unsigned length)
{
    uint8_t *dma = tx_buffer();
    uint32_t deadline = uptime_ticks() + length / USB_PACKET_SIZE + 1;
    unsigned capacity = tx_capacity();
    unsigned remaining = length;
    for (;;) {
        if ((int32_t)deadline < (int32_t)uptime_ticks())
            return 0;
        unsigned status = usb_tx_status();
        if (!(status & USB_CSR_ISO)) {
            if (status & UNDERRUN) {
                usb_write_tx_csr(USB_REPORT_IN, status & ~(UNDERRUN | PACKET_READY));
                continue;
            }
            if (status & FIFO_BUSY) {
                usb_write_tx_csr(USB_REPORT_IN, status & ~(FIFO_BUSY | PACKET_READY));
                continue;
            }
            if (status & PACKET_READY)
                continue;
        }
        unsigned count = capacity < remaining ? capacity : remaining;
        if (buffer) {
            memcpy(dma, buffer, count);
            buffer += count;
        }
        USB_COUNTS[USB_REPORT_IN] = count;
        usb_write_tx_csr(USB_REPORT_IN, usb_tx_status() | PACKET_READY);
        remaining -= count;
        if (!remaining)
            return length;
    }
}
