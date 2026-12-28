#include "usb/endpoint_config.h"
#include "driver/br23.h"
#include "kernel/interrupt.h"
#include "usb/controller.h"
#include "usb/endpoint.h"
#include "usb/usb_state.h"

uint8_t control_dma[USB_DMA_STRIDE] __attribute__((section(".usb_ep0")));
UsbBulkBuffers usb_bulk __attribute__((section(".usb_msd_dma")));

enum { MAX_PACKET = 0x3ff };

/* Both directions use a pair of indirect registers. Disabling -1 clears
 * both bytes, but still reads the previous mask. */
#define UPDATE_INTERRUPT(reg, endpoint, enable)                                                    \
    do {                                                                                           \
        int line = (endpoint);                                                                     \
        critical_enter();                                                                          \
        unsigned mask = usb_read(reg);                                                             \
        mask |= usb_read((reg) + 1) << 8;                                                          \
        if (enable)                                                                                \
            mask |= 1u << line;                                                                    \
        else if (line == -1)                                                                       \
            mask = 0;                                                                              \
        else                                                                                       \
            mask &= (uint16_t)~(1u << line);                                                       \
        usb_write(reg, (uint8_t)mask);                                                             \
        usb_write((reg) + 1, (uint8_t)(mask >> 8));                                                \
        interrupt_unlock();                                                                        \
    } while (0)

void usb_enable_tx(unsigned endpoint)
{
    UPDATE_INTERRUPT(USB_INTRTXE, endpoint, true);
}

void usb_disable_tx(int endpoint)
{
    UPDATE_INTERRUPT(USB_INTRTXE, endpoint, false);
}

/* The SDK indexes data endpoint tables from one. In the EP0 path it
 * also writes the preceding word of the same UsbEndpoints structure.
 * Use byte addresses to avoid indexing outside the member array. */
static inline uint32_t *endpoint_entry(uint32_t *table, unsigned endpoint)
{
    return (uint32_t *)((uintptr_t)table + (endpoint - 1) * sizeof *table);
}

void usb_set_rx_bank(unsigned endpoint, const uint8_t *buffer)
{
    UsbEndpoints *endpoints = usb_state.endpoints[0];
    if (endpoints)
        *endpoint_entry(endpoints->rx_bank, endpoint) = (uintptr_t)buffer;
}

void usb_enable_rx(unsigned endpoint)
{
    UPDATE_INTERRUPT(USB_INTRRXE, endpoint, true);
}

void usb_disable_rx(int endpoint)
{
    UPDATE_INTERRUPT(USB_INTRRXE, endpoint, false);
}
#undef UPDATE_INTERRUPT

void usb_open_endpoint(unsigned address, UsbTransfer type, bool interrupts, uint8_t *buffer)
{
    if (address & USB_IN) {
        UsbEndpoints *endpoints = usb_state.endpoints[0];
        unsigned endpoint = address & USB_ENDPOINT_MASK;
        if (endpoints) {
            if (!endpoint) {
                USB_CONTROL_ADDRESS = (uintptr_t)buffer;
                endpoints->control = buffer;
            } else {
                unsigned slot = endpoint - 1;
                USB_DMA[slot].tx = (uintptr_t)buffer;
                endpoints->tx[slot] = (uintptr_t)buffer;
            }
            *endpoint_entry(endpoints->tx_size, endpoint) = USB_PACKET_SIZE;
        }
        critical_enter();
        usb_select(endpoint);
        usb_write(USB_TXMAXP, MAX_PACKET);
        interrupt_unlock();
        usb_write_tx_csr(endpoint, USB_TX_FLUSH | USB_TX_CLEAR_TOGGLE);
        if (type == USB_ISOCHRONOUS)
            usb_write_tx_csr(endpoint, USB_CSR_ISO);
        if (interrupts)
            usb_enable_tx(endpoint);
        else
            usb_disable_tx((int)endpoint);
    } else {
        unsigned endpoint = address;
        usb_assign_rx(0, endpoint, buffer);
        UsbEndpoints *endpoints = usb_state.endpoints[0];
        if (endpoints)
            *endpoint_entry(endpoints->rx_size, endpoint) = USB_PACKET_SIZE;
        critical_enter();
        usb_select(endpoint);
        usb_write(USB_RXMAXP, MAX_PACKET);
        interrupt_unlock();
        usb_write_rx_csr(endpoint, USB_RX_FLUSH | USB_RX_CLEAR_TOGGLE);
        if (type == USB_BULK)
            usb_set_rx_bank(endpoint, buffer);
        else {
            usb_set_rx_bank(endpoint, NULL);
            if (type == USB_ISOCHRONOUS)
                usb_write_rx_csr(endpoint, USB_CSR_ISO);
        }
        if (interrupts)
            usb_enable_rx(endpoint);
        else
            usb_disable_rx((int)endpoint);
    }
}
