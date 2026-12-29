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
typedef enum { USB_READ_POLL, USB_READ_WAIT } UsbReadMode;

typedef struct {
    uint8_t *control;
    uint32_t reserved;
    uint32_t tx[USB_ENDPOINTS], tx_bank[USB_ENDPOINTS];
    uint32_t rx[USB_ENDPOINTS], rx_bank[USB_ENDPOINTS];
    uint32_t tx_size[USB_ENDPOINTS], rx_size[USB_ENDPOINTS];
} UsbEndpoints;

_Static_assert(sizeof(UsbEndpoints) == 104 && offsetof(UsbEndpoints, tx) == 8 &&
                   offsetof(UsbEndpoints, tx_bank) == 24 && offsetof(UsbEndpoints, rx) == 40 &&
                   offsetof(UsbEndpoints, rx_bank) == 56 && offsetof(UsbEndpoints, tx_size) == 72 &&
                   offsetof(UsbEndpoints, rx_size) == 88,
               "BR23 endpoint state");

/* EP1 uses two banks per direction in bulk mode. HID reuses the IN bank. */
typedef struct {
    uint8_t tx[2 * USB_DMA_STRIDE];
    uint8_t rx[2 * USB_DMA_STRIDE];
} UsbBulkBuffers;

_Static_assert(offsetof(UsbBulkBuffers, rx) == 136 && sizeof(UsbBulkBuffers) == 272,
               "EP1 bulk DMA banks");

unsigned usb_send(const uint8_t *buffer, unsigned length);
/* The gamepad controls report pacing on EP1. */
void usb_send_report(const uint8_t *buffer, uint8_t length);

#endif
