#include "usb/receive.h"
#include "kernel/interrupt.h"
#include "kernel/tick.h"
#include "usb/controller.h"
#include "usb/endpoint.h"
#include "usb/hid.h"
#include "usb/usb_state.h"
#include <string.h>

uint8_t hid_rx[USB_DMA_STRIDE] __attribute__((section(".usb_hid_dma")));
uint8_t usb_aux_tx[USB_PACKET_SIZE + 2] __attribute__((section(".usb_hid_dma")));

enum { RX_STATUS_CLEAR = 0x174 };

static unsigned received(unsigned endpoint)
{
    critical_enter();
    usb_select(endpoint);
    unsigned count = 0;
    if (usb_read(USB_RXCSR_L) & USB_RX_READY) {
        count = usb_read(USB_RXCOUNT_L);
        count |= usb_read(USB_RXCOUNT_H) << 8;
    }
    interrupt_unlock();
    return count;
}

unsigned usb_read_packet(unsigned endpoint, uint8_t *buffer, unsigned length, UsbReadMode mode)
{
    uint32_t deadline = uptime_ticks() + length / USB_PACKET_SIZE + 1;
    unsigned total = 0;
    unsigned remaining = length;
    bool more;
    if (!remaining)
        return 0;
    do {
        if ((int32_t)deadline < (int32_t)uptime_ticks())
            return 0;
        unsigned count = received(endpoint);
        if (count) {
            unsigned status = usb_rx_status(endpoint);
            uint8_t *packet = usb_take_rx(endpoint);
            usb_write_rx_csr(endpoint, (status & ~RX_STATUS_CLEAR) | USB_RX_FLUSH);
            if (buffer) {
                memcpy(buffer, packet, count);
                buffer += count;
            }
            remaining -= count;
            total += count;
            more = true;
        } else {
            more = mode != USB_READ_POLL;
        }
    } while (remaining && more);
    return total;
}

void hid_receive(UsbDevice *device, unsigned endpoint)
{
    (void)device;
    unsigned count = usb_read_packet(endpoint, NULL, USB_PACKET_SIZE, USB_READ_POLL);
    uint8_t ready = usb_state.hid_ready_mask;
    if (!ready)
        usb_state.hid_bank = 0;
    unsigned bank = usb_state.hid_bank;
    /* Even an empty completion publishes a bank. A short packet keeps
     * the rest of the previous transfer in that bank. */
    for (unsigned i = 0; i < count; ++i)
        usb_state.hid_mailbox[bank][i] = hid_rx[i];
    usb_state.hid_ready_mask = ready | (!bank ? HID_FIRST_READY : HID_SECOND_READY);
    usb_state.hid_bank = !bank;
}

unsigned usb_read_blocks(unsigned endpoint, uint8_t *data, unsigned length)
{
    uint32_t deadline = uptime_ticks() + length / USB_PACKET_SIZE + 1;
    unsigned done = 0;
    while (length) {
        if ((int32_t)deadline < (int32_t)uptime_ticks())
            return 0;
        critical_enter();
        usb_select(endpoint);
        unsigned status = usb_read(USB_RXCSR_L);
        if (status & USB_RX_READY) {
            uint8_t *packet = usb_take_rx(endpoint);
            usb_write(USB_RXCSR_L, (status & (uint8_t)~RX_STATUS_CLEAR) | USB_RX_FLUSH);
            interrupt_unlock();
            if (data) {
                memcpy(data, packet, USB_PACKET_SIZE);
                data += USB_PACKET_SIZE;
            }
            length -= USB_PACKET_SIZE;
            done += USB_PACKET_SIZE;
        } else {
            interrupt_unlock();
        }
    }
    return done;
}

bool hid_report_pending(void)
{
    return usb_state.hid_ready_mask;
}

bool hid_take_report(uint8_t report[USB_PACKET_SIZE])
{
    uint8_t ready = usb_state.hid_ready_mask;
    if (!ready)
        return false;
    if (ready & HID_FIRST_READY) {
        memcpy(report, usb_state.hid_mailbox[0], USB_PACKET_SIZE);
        usb_state.hid_ready_mask &= ~HID_FIRST_READY;
    } else if (ready & HID_SECOND_READY) {
        memcpy(report, usb_state.hid_mailbox[1], USB_PACKET_SIZE);
        usb_state.hid_ready_mask &= ~HID_SECOND_READY;
    } else {
        usb_state.hid_ready_mask = 0;
    }
    return true;
}
