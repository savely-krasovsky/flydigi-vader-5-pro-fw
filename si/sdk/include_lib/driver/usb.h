#ifndef SI_DRIVER_USB_H
#define SI_DRIVER_USB_H

#include <stdbool.h>
#include <stdint.h>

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
    USB_TX_CLEAR_TOGGLE = 0x40,
    USB_RX_FLUSH = 0x10,
    USB_RX_CLEAR_TOGGLE = 0x80,
    USB_CSR_ISO = 0x4000
};

/* USB_INTRUSB and its mask. */
enum { USB_EVENT_SUSPEND = 1, USB_EVENT_RESUME = 2, USB_EVENT_RESET = 4 };

/* USB_POWER */
enum { USB_ENABLE_SUSPEND = 1 };

void usb_phy_start(void);
void usb_phy_stop(void);
void usb_phy_disconnect(void);
void usb_phy_enable_io(void);
void usb_phy_input(bool enable);
void usb_phy_resume(void);
void usb_suspend(void);
void usb_disable(void);

void usb_set_address(unsigned address);
unsigned usb_read_power(void);
void usb_write_power(unsigned value);
void usb_enable_events(unsigned mask);
unsigned usb_control_status(void);
void usb_control_write(unsigned command);

void usb_reset_tx_fifo(unsigned endpoint);
void usb_reset_rx_fifo(unsigned endpoint);
void usb_set_tx_dma(unsigned endpoint, uintptr_t address);
void usb_set_rx_dma(unsigned endpoint, uintptr_t address);
void usb_set_tx_count(unsigned endpoint, unsigned count);

void usb_enable_endpoint(unsigned endpoint);
void usb_disable_endpoint(unsigned endpoint);
void usb_disable_data_endpoints(unsigned last);

/* Transmit and receive interrupt masks are separate from endpoint gates. */
void usb_enable_tx(unsigned endpoint);
void usb_disable_tx(int endpoint);
void usb_enable_rx(unsigned endpoint);
void usb_disable_rx(int endpoint);

void usb_read_intr(uint8_t port, unsigned *bus, unsigned *tx, unsigned *rx);
void usb_read_intre(uint8_t port, unsigned *bus, unsigned *tx, unsigned *rx);

unsigned usb_tx_status(unsigned endpoint);
unsigned usb_rx_count(unsigned endpoint);
unsigned usb_rx_status(unsigned endpoint);
void usb_write_rx_csr(unsigned endpoint, unsigned value);
void usb_write_tx_csr(unsigned endpoint, unsigned value);

/* Block transfers touch only the low byte of RXCSR. Keep interrupts masked
 * from the endpoint selection through DMA rearming and acknowledgement. */
uint8_t usb_rx_status_low_locked(unsigned endpoint);
void usb_write_rx_low_locked(uint8_t value);

#endif
