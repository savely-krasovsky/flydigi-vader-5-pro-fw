#ifndef SI_USB_USB_STATE_H
#define SI_USB_USB_STATE_H

#include "usb/device.h"
#include "usb/endpoint.h"

typedef struct {
    UsbWorkspace *workspace;
    UsbEndpoints *endpoints[1];
    UsbCompletion rx[USB_ENDPOINTS + 1];
    UsbCompletion tx_done[USB_ENDPOINTS + 1];
    volatile uint32_t idle;
    uint8_t hid_ready_mask;
    uint8_t hid_bank;
    uint8_t hid_mailbox[2][USB_PACKET_SIZE];
} UsbState;

extern UsbState usb_state;
extern uint8_t control_dma[USB_DMA_STRIDE];
extern UsbBulkBuffers usb_bulk;
extern uint8_t hid_rx[USB_DMA_STRIDE];
extern uint8_t usb_aux_tx[USB_PACKET_SIZE + 2];

#endif
