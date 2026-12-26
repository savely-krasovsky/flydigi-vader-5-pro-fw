#include "usb/endpoint.h"
#include "reconstruction/initial.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/tick.h"
#include "usb/controller.h"
#include <string.h>

enum {
    TX_INTERRUPT = 7,
    RX_INTERRUPT = 9,
    TX_MAX_PACKET = 16,
    TX_CONTROL = 17,
    RX_MAX_PACKET = 19,
    RX_CONTROL = 20,
    RX_COUNT = 22,
    PACKET_READY = 1,
    FIFO_BUSY = 2,
    UNDERRUN = 4,
    TX_FLUSH = 8,
    CLEAR_TOGGLE = 0x40,
    RX_FLUSH = 0x10,
    RX_CLEAR_TOGGLE = 0x80,
    ISOCHRONOUS = 0x4000
};

uint8_t usb_tx[2 * USB_DMA_STRIDE];

void usb_assign_rx(unsigned port, unsigned endpoint, uint8_t *buffer)
{
    UsbEndpoints *endpoints = controller.endpoints[port];
    if (!endpoints)
        return;
    if (!endpoint) {
        USB_CONTROL_ADDRESS = (uintptr_t)buffer;
        endpoints->control = buffer;
    } else {
        USB_DMA[endpoint - 1].rx = (uintptr_t)buffer;
        endpoints->rx[endpoint - 1] = buffer;
    }
}

uint8_t *usb_take_rx(unsigned endpoint)
{
    UsbEndpoints *endpoints = controller.endpoints[0];
    if (!endpoints)
        return NULL;
    if (!endpoint)
        return endpoints->control;
    unsigned slot = endpoint - 1;
    uint8_t *packet = endpoints->rx[slot];
    uint8_t *first = endpoints->rx_bank[slot];
    if (first)
        usb_assign_rx(0, endpoint, packet == first ? first + USB_DMA_STRIDE : first);
    return packet;
}

void usb_set_rx_bank(unsigned endpoint, uint8_t *buffer)
{
    if (controller.endpoints[0])
        controller.endpoints[0]->rx_bank[endpoint - 1] = buffer;
}

void usb_write_rx_csr(unsigned endpoint, unsigned value)
{
    critical_enter();
    usb_select(endpoint);
    usb_write(RX_CONTROL, (uint8_t)value);
    usb_write(RX_CONTROL + 1, value >> 8);
    interrupt_unlock();
}

void usb_write_tx_csr(unsigned endpoint, unsigned value)
{
    critical_enter();
    usb_select(endpoint);
    usb_write(TX_CONTROL, (uint8_t)value);
    usb_write(TX_CONTROL + 1, value >> 8);
    interrupt_unlock();
}

static void enable_interrupt(unsigned reg, unsigned endpoint)
{
    critical_enter();
    unsigned low = usb_read(reg) | (1u << endpoint);
    unsigned high = usb_read(reg + 1);
    usb_write(reg, (uint8_t)low);
    usb_write(reg + 1, high | (low >> 8));
    interrupt_unlock();
}

static void disable_interrupt(unsigned reg, int endpoint)
{
    critical_enter();
    unsigned mask = usb_read(reg);
    mask |= usb_read(reg + 1) << 8;
    mask = endpoint == -1 ? 0 : mask & ~(1u << endpoint);
    usb_write(reg, (uint8_t)mask);
    usb_write(reg + 1, mask >> 8);
    interrupt_unlock();
}

void usb_enable_tx(unsigned endpoint)
{
    enable_interrupt(TX_INTERRUPT, endpoint);
}

void usb_disable_tx(int endpoint)
{
    disable_interrupt(TX_INTERRUPT, endpoint);
}

void usb_enable_rx(unsigned endpoint)
{
    enable_interrupt(RX_INTERRUPT, endpoint);
}

void usb_disable_rx(int endpoint)
{
    disable_interrupt(RX_INTERRUPT, endpoint);
}

void usb_open_endpoint(unsigned address, UsbTransfer type, bool interrupts, uint8_t *buffer)
{
    UsbEndpoints *endpoints = controller.endpoints[0];
    unsigned endpoint = address & 15;
    unsigned slot = endpoint - 1;
    if (address & USB_IN) {
        if (endpoints) {
            USB_DMA[slot].tx = (uintptr_t)buffer;
            endpoints->tx[slot] = buffer;
            endpoints->tx_size[slot] = USB_PACKET_SIZE;
        }
        critical_enter();
        usb_select(endpoint);
        usb_write(TX_MAX_PACKET, 0x3ff);
        interrupt_unlock();
        usb_write_tx_csr(endpoint, TX_FLUSH | CLEAR_TOGGLE);
        if (type == USB_ISOCHRONOUS)
            usb_write_tx_csr(endpoint, ISOCHRONOUS);
        if (interrupts)
            usb_enable_tx(endpoint);
        else
            usb_disable_tx(endpoint);
    } else {
        usb_assign_rx(0, endpoint, buffer);
        if (endpoints)
            endpoints->rx_size[slot] = USB_PACKET_SIZE;
        critical_enter();
        usb_select(endpoint);
        usb_write(RX_MAX_PACKET, 0x3ff);
        interrupt_unlock();
        usb_write_rx_csr(endpoint, RX_FLUSH | RX_CLEAR_TOGGLE);
        usb_set_rx_bank(endpoint, type == USB_BULK ? buffer : NULL);
        if (type == USB_ISOCHRONOUS)
            usb_write_rx_csr(endpoint, ISOCHRONOUS);
        if (interrupts)
            usb_enable_rx(endpoint);
        else
            usb_disable_rx(endpoint);
    }
}

static unsigned received(unsigned endpoint)
{
    critical_enter();
    usb_select(endpoint);
    unsigned count = 0;
    if (usb_read(RX_CONTROL) & PACKET_READY) {
        count = usb_read(RX_COUNT);
        count |= usb_read(RX_COUNT + 1) << 8;
    }
    interrupt_unlock();
    return count;
}

static bool expired(uint32_t deadline)
{
    return (int32_t)deadline < (int32_t)runtime.jiffies;
}

unsigned usb_read_packet(unsigned endpoint, uint8_t *buffer, unsigned length, bool wait)
{
    uint32_t deadline = runtime.jiffies + length / USB_PACKET_SIZE + 1;
    unsigned total = 0;
    while (length) {
        if (expired(deadline))
            return 0;
        unsigned count = received(endpoint);
        if (!count) {
            if (!wait)
                break;
            continue;
        }
        /* EP0's count registers are RXCSR on the other endpoints. */
        unsigned status = usb_rx_count(endpoint);
        uint8_t *packet = usb_take_rx(endpoint);
        usb_write_rx_csr(endpoint, (status & ~0x174u) | RX_FLUSH);
        if (buffer) {
            memcpy(buffer, packet, count);
            buffer += count;
        }
        total += count;
        length -= count;
    }
    return total;
}

static unsigned usb_tx_status(void)
{
    critical_enter();
    usb_select(1);
    unsigned status = usb_read(TX_CONTROL);
    status |= usb_read(TX_CONTROL + 1) << 8;
    interrupt_unlock();
    return status;
}

unsigned usb_send(const uint8_t *buffer, unsigned length)
{
    UsbEndpoints *endpoints = controller.endpoints[0];
    uint8_t *dma = endpoints ? endpoints->tx[0] : NULL;
    unsigned capacity = endpoints ? endpoints->tx_size[0] : 0;
    uint32_t deadline = runtime.jiffies + length / USB_PACKET_SIZE + 1;
    unsigned remaining = length;
    for (;;) {
        if (expired(deadline))
            return 0;
        unsigned status = usb_tx_status();
        if (!(status & ISOCHRONOUS)) {
            if (status & UNDERRUN) {
                usb_write_tx_csr(1, status & ~(UNDERRUN | PACKET_READY));
                continue;
            }
            if (status & FIFO_BUSY) {
                usb_write_tx_csr(1, status & ~(FIFO_BUSY | PACKET_READY));
                continue;
            }
            if (status & PACKET_READY)
                continue;
        }
        unsigned count = remaining < capacity ? remaining : capacity;
        if (buffer) {
            memcpy(dma, buffer, count);
            buffer += count;
        }
        USB_COUNTS[1] = count;
        usb_write_tx_csr(1, usb_tx_status() | PACKET_READY);
        remaining -= count;
        if (!remaining)
            return length;
    }
}

void usb_send_report(const uint8_t *buffer, uint8_t length)
{
    if (controller.usb_suspended != 1 && (controller.link_state & 1))
        usb_send(buffer, length);
}
