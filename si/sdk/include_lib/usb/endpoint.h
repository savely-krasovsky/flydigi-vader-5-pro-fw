#ifndef SI_ENDPOINT_H
#define SI_ENDPOINT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    USB_ENDPOINTS = 4,
    /* Mass storage uses the first endpoint in both directions. */
    USB_MASS_ENDPOINT = 1,
    USB_REPORT_IN = 1,
    USB_REPORT_OUT = 2,
    USB_AUX_IN = 2, /* The second interface of the composite mode. */
    USB_ENDPOINT_MASK = 15,
    USB_IN = 0x80,
    USB_PACKET_SIZE = 64,
    USB_DMA_STRIDE = USB_PACKET_SIZE + 4
};

typedef enum { USB_CONTROL_TRANSFER, USB_ISOCHRONOUS, USB_BULK, USB_INTERRUPT } UsbTransfer;
enum { USB_READ_POLL, USB_READ_WAIT };

/* EP1 uses two banks per direction in bulk mode. HID reuses the IN bank. */
typedef struct {
    uint8_t tx[2 * USB_DMA_STRIDE];
    uint8_t rx[2 * USB_DMA_STRIDE];
} UsbBulkBuffers;

_Static_assert(offsetof(UsbBulkBuffers, rx) == 136 && sizeof(UsbBulkBuffers) == 272,
               "EP1 bulk DMA banks");

#endif
