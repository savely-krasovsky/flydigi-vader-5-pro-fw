#ifndef SI_USB_CONTROLLER_H
#define SI_USB_CONTROLLER_H

#include <stdint.h>

/* Indirect register addresses. Registers from CSR0 onwards refer to
 * the endpoint selected by INDEX. */
enum {
    USB_FADDR = 0,
    USB_POWER = 1,
    USB_INTRTX = 2,
    USB_INTRRX = 4,
    USB_INTRUSB = 6,
    USB_INTRTXE = 7,
    USB_INTRRXE = 9,
    USB_INTRUSBE = 11,
    USB_INDEX = 14,
    USB_TXMAXP = 16,
    USB_CSR0 = 17,
    USB_TXCSR_L = 17,
    USB_TXCSR_H = 18,
    USB_RXMAXP = 19,
    USB_RXCSR_L = 20,
    USB_RXCSR_H = 21,
    USB_RXCOUNT_L = 22,
    USB_RXCOUNT_H = 23
};

enum {
    USB_RX_READY = 1,
    USB_TX_READY = 2,
    USB_SENT_STALL = 4,
    USB_DATA_END = 8,
    USB_SETUP_END = 16,
    USB_SEND_STALL = 32,
    USB_CLEAR_RX = 64,
    USB_CLEAR_SETUP = 128
};

enum {
    USB_TX_FLUSH = 8,
    USB_TX_CLEAR_TOGGLE = 0x40,
    USB_RX_FLUSH = 0x10,
    USB_RX_CLEAR_TOGGLE = 0x80,
    USB_CSR_ISO = 0x4000
};

enum { USB_PHY_ON = 1, USB_RELEASE_RESET = 4, USB_PIN_MODE = (1u << 8) | (1u << 11) };

/* USB_INTRUSB and its mask. */
enum { USB_EVENT_SUSPEND = 1, USB_EVENT_RESUME = 2, USB_EVENT_RESET = 4 };

/* USB_POWER */
enum { USB_ENABLE_SUSPEND = 1 };

/* EP1..EP4 occupy the disable bits in the main control register. */
#define USB_EP_DISABLE(endpoint) (1u << (19 + (endpoint)))

typedef struct {
    unsigned bus, tx, rx;
} UsbInterrupts;

UsbInterrupts usb_pending_events(void);
void usb_write(unsigned reg, unsigned value);
void usb_select(unsigned endpoint);
unsigned usb_read(unsigned reg);
unsigned usb_rx_status(unsigned endpoint);
void usb_write_rx_csr(unsigned endpoint, unsigned value);
void usb_write_tx_csr(unsigned endpoint, unsigned value);
void usb_assign_rx(unsigned port, unsigned endpoint, uint8_t *buffer);
uint8_t *usb_take_rx(unsigned endpoint);

#endif
