#include "usb/endpoint.h"
#include "reconstruction/initial.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/tick.h"
#include "usb/controller.h"
#include <string.h>

enum { PACKET_READY = 1, FIFO_BUSY = 2, UNDERRUN = 4 };

uint8_t usb_tx[2 * USB_DMA_STRIDE];

static unsigned received(unsigned endpoint)
{
    critical_enter();
    usb_select(endpoint);
    unsigned count = 0;
    if (usb_read(USB_RXCSR_L) & PACKET_READY) {
        count = usb_read(USB_RXCOUNT_L);
        count |= usb_read(USB_RXCOUNT_H) << 8;
    }
    interrupt_unlock();
    return count;
}

static bool expired(uint32_t deadline)
{
    return (int32_t)deadline < (int32_t)runtime.jiffies;
}

unsigned usb_read_packet(unsigned endpoint, uint8_t *buffer, unsigned length, bool wait)
{
    uint32_t deadline = runtime.jiffies + length / USB_PACKET_SIZE + 1;
    unsigned total = 0;
    while (length) {
        if (expired(deadline))
            return 0;
        unsigned count = received(endpoint);
        if (!count) {
            if (!wait)
                break;
            continue;
        }
        unsigned status = usb_rx_status(endpoint);
        uint8_t *packet = usb_take_rx(endpoint);
        usb_write_rx_csr(endpoint, (status & ~0x174u) | USB_RX_FLUSH);
        if (buffer) {
            memcpy(buffer, packet, count);
            buffer += count;
        }
        total += count;
        length -= count;
    }
    return total;
}

static unsigned usb_tx_status(void)
{
    critical_enter();
    usb_select(1);
    unsigned status = usb_read(USB_TXCSR_L);
    status |= usb_read(USB_TXCSR_H) << 8;
    interrupt_unlock();
    return status;
}

unsigned usb_send(const uint8_t *buffer, unsigned length)
{
    UsbEndpoints *endpoints = controller.endpoints[0];
    uint8_t *dma = endpoints ? (uint8_t *)endpoints->tx[0] : NULL;
    unsigned capacity = endpoints ? endpoints->tx_size[0] : 0;
    uint32_t deadline = runtime.jiffies + length / USB_PACKET_SIZE + 1;
    unsigned remaining = length;
    for (;;) {
        if (expired(deadline))
            return 0;
        unsigned status = usb_tx_status();
        if (!(status & USB_CSR_ISO)) {
            if (status & UNDERRUN) {
                usb_write_tx_csr(1, status & ~(UNDERRUN | PACKET_READY));
                continue;
            }
            if (status & FIFO_BUSY) {
                usb_write_tx_csr(1, status & ~(FIFO_BUSY | PACKET_READY));
                continue;
            }
            if (status & PACKET_READY)
                continue;
        }
        unsigned count = remaining < capacity ? remaining : capacity;
        if (buffer) {
            memcpy(dma, buffer, count);
            buffer += count;
        }
        USB_COUNTS[1] = count;
        usb_write_tx_csr(1, usb_tx_status() | PACKET_READY);
        remaining -= count;
        if (!remaining)
            return length;
    }
}

void usb_send_report(const uint8_t *buffer, uint8_t length)
{
    if (controller.usb_suspended != 1 && (controller.link_state & 1))
        usb_send(buffer, length);
}
