#include "usb/endpoint_config.h"
#include "driver/usb.h"
#include "kernel/interrupt.h"
#include "usb/endpoint.h"
#include "usb/usb_state.h"

uint8_t control_dma[USB_DMA_STRIDE] __attribute__((section(".usb_ep0")));
UsbBulkBuffers usb_bulk __attribute__((section(".usb_msd_dma")));

enum { MAX_PACKET = 0x3ff };

void usb_assign_rx(unsigned port, unsigned endpoint, uint8_t *buffer)
{
    UsbEndpoints *endpoints = usb_state.endpoints[port];
    if (!endpoints)
        return;
    usb_set_rx_dma(endpoint, buffer);
    if (!endpoint)
        endpoints->control = buffer;
    else
        endpoints->rx[endpoint - 1] = (uintptr_t)buffer;
}

uint8_t *usb_take_rx(unsigned endpoint)
{
    UsbEndpoints *endpoints = usb_state.endpoints[0];
    if (!endpoints)
        return NULL;
    if (!endpoint)
        return endpoints->control;
    unsigned slot = endpoint - 1;
    uintptr_t first = endpoints->rx_bank[slot];
    uintptr_t active = endpoints->rx[slot];
    if (!first)
        return (uint8_t *)active;

    /* The bank pair owns the returned address. Any assignment other
     * than the first bank selects the second, including a cleared DMA
     * address. Rearm the other bank before returning the completed one. */
    if (active == first) {
        usb_assign_rx(0, endpoint, (uint8_t *)(first + USB_DMA_STRIDE));
        return (uint8_t *)usb_state.endpoints[0]->rx_bank[slot];
    }
    usb_assign_rx(0, endpoint, (uint8_t *)first);
    return (uint8_t *)(usb_state.endpoints[0]->rx_bank[slot] + USB_DMA_STRIDE);
}

/* The SDK indexes data endpoint tables from one. In the EP0 path it
 * also writes the preceding word of the same UsbEndpoints structure.
 * Use byte addresses to avoid indexing outside the member array. */
static inline uint32_t *endpoint_entry(uint32_t *table, unsigned endpoint)
{
    return (uint32_t *)((uintptr_t)table + (endpoint - 1) * sizeof *table);
}

static void usb_set_rx_bank(unsigned endpoint, const uint8_t *buffer)
{
    UsbEndpoints *endpoints = usb_state.endpoints[0];
    if (endpoints)
        *endpoint_entry(endpoints->rx_bank, endpoint) = (uintptr_t)buffer;
}

void usb_open_endpoint(unsigned address, UsbTransfer type, bool interrupts, uint8_t *buffer)
{
    if (address & USB_IN) {
        UsbEndpoints *endpoints = usb_state.endpoints[0];
        unsigned endpoint = address & USB_ENDPOINT_MASK;
        if (endpoints) {
            usb_set_tx_dma(endpoint, buffer);
            if (!endpoint)
                endpoints->control = buffer;
            else
                endpoints->tx[endpoint - 1] = (uintptr_t)buffer;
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
