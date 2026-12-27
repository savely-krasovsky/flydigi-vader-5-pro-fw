#include "usb/endpoint.h"
#include "reconstruction/initial.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "usb/controller.h"
#include "usb/media.h"
#include <stdbool.h>
#include <string.h>

enum { PACKET_READY = 1, FIFO_BUSY = 2, UNDERRUN = 4 };

void usb_send_report(const uint8_t *buffer, uint8_t length)
{
    bool paused = controller.input_paused_for_update == 1;
    bool configured = controller.link_state & 1;
    bool ready = !paused && configured;
    if (ready)
        usb_send(buffer, length);
}

/* EP1 status reads and the mass-storage transmit entry use short
 * branches within the same controller path. */
#pragma code_seg(".text.usb_tx_status")

static inline uint8_t *tx_buffer(void)
{
    UsbEndpoints *endpoints = controller.endpoints[0];
    return endpoints ? (uint8_t *)endpoints->tx[0] : NULL;
}

static inline unsigned tx_capacity(void)
{
    UsbEndpoints *endpoints = controller.endpoints[0];
    return endpoints ? endpoints->tx_size[0] : 0;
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
    uint8_t *dma = tx_buffer();
    uint32_t deadline = runtime.jiffies + length / USB_PACKET_SIZE + 1;
    unsigned capacity = tx_capacity();
    unsigned remaining = length;
    for (;;) {
        if ((int32_t)deadline < (int32_t)runtime.jiffies)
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
        unsigned count = capacity < remaining ? capacity : remaining;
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

unsigned mass_send(const uint8_t *data, unsigned length)
{
    return usb_send(data, length);
}

#pragma code_seg()
