#ifndef SI_ENDPOINT_H
#define SI_ENDPOINT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    USB_ENDPOINTS = 4,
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
extern uint8_t control_dma[USB_DMA_STRIDE];
extern UsbBulkBuffers usb_bulk;

void usb_assign_rx(unsigned port, unsigned endpoint, uint8_t *buffer);
uint8_t *usb_take_rx(unsigned endpoint);
void usb_write_rx_csr(unsigned endpoint, unsigned value);
void usb_write_tx_csr(unsigned endpoint, unsigned value);
void usb_enable_tx(unsigned endpoint);
void usb_disable_tx(int endpoint);
void usb_enable_rx(unsigned endpoint);
void usb_disable_rx(int endpoint);
void usb_set_rx_bank(unsigned endpoint, uint8_t *buffer);
/* Use EP1..4 for data endpoints. The control endpoint normally has its own setup path. */
void usb_open_endpoint(unsigned address, UsbTransfer type, bool interrupts, uint8_t *buffer);
unsigned usb_read_packet(unsigned endpoint, uint8_t *buffer, unsigned length, UsbReadMode mode);
/* Read whole 64-byte packets from a double-buffered OUT endpoint. */
unsigned usb_read_blocks(unsigned endpoint, uint8_t *data, unsigned length);
unsigned usb_send(const uint8_t *buffer, unsigned length);
void usb_send_report(const uint8_t *buffer, uint8_t length);

#endif
