#include "usb/receive.h"
#include "driver/usb.h"
#include "kernel/interrupt.h"
#include "usb/endpoint.h"
#include "usb/usb_state.h"
#include <string.h>

uint8_t hid_rx[USB_DMA_STRIDE] __attribute__((section(".usb_hid_dma")));
uint8_t usb_aux_tx[USB_PACKET_SIZE + 2] __attribute__((section(".usb_hid_dma")));

enum { HID_FIRST_READY = 1, HID_SECOND_READY = 2 };

void hid_receive(UsbDevice *device, unsigned endpoint)
{
    (void)device;
    unsigned count = usb_g_ep_read(0, endpoint, NULL, USB_PACKET_SIZE, USB_READ_POLL);
    uint8_t ready = usb_state.hid_ready_mask;
    if (!ready)
        usb_state.hid_bank = 0;
    unsigned bank = usb_state.hid_bank;
    /* Even an empty completion publishes a bank. A short packet keeps
     * the rest of the previous transfer in that bank. */
    for (unsigned i = 0; i < count; ++i)
        usb_state.hid_mailbox[bank][i] = hid_rx[i];
    irq_barrier();
    usb_state.hid_ready_mask = ready | (!bank ? HID_FIRST_READY : HID_SECOND_READY);
    usb_state.hid_bank = !bank;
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
    /* The task reads the bank after seeing its bit and releases it after
     * the copy. As on the board, a third OUT can overwrite a full bank. */
    irq_barrier();
    if (ready & HID_FIRST_READY) {
        memcpy(report, usb_state.hid_mailbox[0], USB_PACKET_SIZE);
        irq_barrier();
        usb_state.hid_ready_mask &= ~HID_FIRST_READY;
    } else if (ready & HID_SECOND_READY) {
        memcpy(report, usb_state.hid_mailbox[1], USB_PACKET_SIZE);
        irq_barrier();
        usb_state.hid_ready_mask &= ~HID_SECOND_READY;
    } else {
        usb_state.hid_ready_mask = 0;
    }
    return true;
}
