#include "driver/usb.h"
#include "cpu/br23/usb_regs.h"
#include "driver/br23.h"
#include "kernel/interrupt.h"
#include <stdbool.h>

enum { USB_RELEASE_RESET = 4, READ = 1u << 14, ACK = 1u << 15, RETRIES = 20000 };

/* EP0 shares a DMA address between directions. */
void usb_set_tx_dma(unsigned endpoint, uintptr_t address)
{
    if (!endpoint)
        USB_CONTROL_ADDRESS = address;
    else
        USB_DMA[endpoint - 1].tx = address;
}

void usb_set_rx_dma(unsigned endpoint, uintptr_t address)
{
    if (!endpoint)
        USB_CONTROL_ADDRESS = address;
    else
        USB_DMA[endpoint - 1].rx = address;
}

void usb_set_tx_count(unsigned endpoint, unsigned count)
{
    USB_COUNTS[endpoint] = count;
}

/* The disable bits for EP1..EP4 start at bit 20. */
#define USB_EP_DISABLE(endpoint) (1u << (19 + (endpoint)))

void usb_enable_endpoint(unsigned endpoint)
{
    USB_CONTROL &= ~USB_EP_DISABLE(endpoint);
}

void usb_disable_endpoint(unsigned endpoint)
{
    USB_CONTROL |= USB_EP_DISABLE(endpoint);
}

void usb_disable_data_endpoints(unsigned last)
{
    /* SI gates the endpoints one at a time, leaving EP0 available. */
    for (unsigned endpoint = 1; endpoint <= last; endpoint++)
        usb_disable_endpoint(endpoint);
}

void usb_write(unsigned reg, unsigned value)
{
    if (!(USB_CONTROL & USB_RELEASE_RESET))
        return;
    USB_CONTROL1 = (uint16_t)(reg << 8) | (uint8_t)value;
    __builtin_pi32v2_csync();
    unsigned retries = RETRIES;
    while (!(USB_CONTROL1 & ACK))
        if (!retries--)
            return;
}

void usb_select(unsigned endpoint)
{
    usb_write(USB_INDEX, endpoint);
}

unsigned usb_read(unsigned reg)
{
    if (!(USB_CONTROL & USB_RELEASE_RESET))
        return 0;
    USB_CONTROL1 = READ | (uint16_t)(reg << 8);
    __builtin_pi32v2_csync();
    unsigned retries = RETRIES;
    while (!(USB_CONTROL1 & ACK))
        if (!retries--)
            return 0;
    return (uint8_t)USB_CONTROL1;
}

/* Access each pair low byte first, with the endpoint selected and
 * interrupts masked until both bytes have been transferred. */
static unsigned read_pair(unsigned reg)
{
    unsigned low = usb_read(reg);
    return low | (usb_read(reg + 1) << 8);
}

static unsigned read_status(unsigned endpoint, unsigned reg)
{
    critical_enter();
    usb_select(endpoint);
    unsigned status = read_pair(reg);
    local_irq_enable();
    return status;
}

unsigned usb_tx_status(unsigned endpoint)
{
    return read_status(endpoint, USB_TXCSR_L);
}

unsigned usb_rx_status(unsigned endpoint)
{
    return read_status(endpoint, USB_RXCSR_L);
}

uint8_t usb_rx_status_low_locked(unsigned endpoint)
{
    usb_select(endpoint);
    return usb_read(USB_RXCSR_L);
}

void usb_write_rx_low_locked(uint8_t value)
{
    usb_write(USB_RXCSR_L, value);
}

unsigned usb_rx_count(unsigned endpoint)
{
    critical_enter();
    uint8_t status = usb_rx_status_low_locked(endpoint);
    unsigned count = status & USB_RX_READY ? read_pair(USB_RXCOUNT_L) : 0;
    local_irq_enable();
    return count;
}

static void write_status(unsigned endpoint, unsigned reg, unsigned value)
{
    critical_enter();
    usb_select(endpoint);
    usb_write(reg, (uint8_t)value);
    usb_write(reg + 1, value >> 8);
    local_irq_enable();
}

void usb_write_tx_csr(unsigned endpoint, unsigned value)
{
    write_status(endpoint, USB_TXCSR_L, value);
}

void usb_write_rx_csr(unsigned endpoint, unsigned value)
{
    write_status(endpoint, USB_RXCSR_L, value);
}

static void set_packet_limit(unsigned endpoint, unsigned reg)
{
    enum { MAX_PACKET = 0x3ff };
    critical_enter();
    usb_select(endpoint);
    usb_write(reg, MAX_PACKET);
    local_irq_enable();
}

/* SI releases the interrupt mask between MAXP and the FIFO reset. */
void usb_reset_tx_fifo(unsigned endpoint)
{
    enum { USB_TX_FLUSH = 8 };
    set_packet_limit(endpoint, USB_TXMAXP);
    usb_write_tx_csr(endpoint, USB_TX_FLUSH | USB_TX_CLEAR_TOGGLE);
}

void usb_reset_rx_fifo(unsigned endpoint)
{
    set_packet_limit(endpoint, USB_RXMAXP);
    usb_write_rx_csr(endpoint, USB_RX_FLUSH | USB_RX_CLEAR_TOGGLE);
}

void usb_set_address(unsigned address)
{
    critical_enter();
    usb_select(0);
    usb_write(USB_FADDR, address);
    local_irq_enable();
}

void usb_write_power(unsigned value)
{
    critical_enter();
    usb_write(USB_POWER, value);
    local_irq_enable();
}

void usb_enable_events(unsigned mask)
{
    critical_enter();
    usb_write(USB_INTRUSBE, mask);
    local_irq_enable();
}

unsigned usb_read_power(void)
{
    critical_enter();
    unsigned value = usb_read(USB_POWER);
    local_irq_enable();
    return value;
}

unsigned usb_control_status(void)
{
    critical_enter();
    usb_select(0);
    unsigned status = usb_read(USB_CSR0);
    local_irq_enable();
    return status;
}

void usb_control_write(unsigned command)
{
    critical_enter();
    usb_select(0);
    usb_write(USB_CSR0, command);
    local_irq_enable();
}

/* Both directions use a pair of indirect registers. Disabling -1 clears
 * both bytes, but still reads the previous mask. */
static void update_interrupt(unsigned reg, int endpoint, bool enable)
{
    critical_enter();
    unsigned mask = read_pair(reg);
    if (enable)
        mask |= 1u << endpoint;
    else if (endpoint == -1)
        mask = 0;
    else
        mask &= ~(1u << endpoint);
    usb_write(reg, (uint8_t)mask);
    usb_write(reg + 1, (uint8_t)(mask >> 8));
    local_irq_enable();
}

void usb_enable_tx(unsigned endpoint)
{
    update_interrupt(USB_INTRTXE, (int)endpoint, true);
}

void usb_disable_tx(int endpoint)
{
    update_interrupt(USB_INTRTXE, endpoint, false);
}

void usb_enable_rx(unsigned endpoint)
{
    update_interrupt(USB_INTRRXE, (int)endpoint, true);
}

void usb_disable_rx(int endpoint)
{
    update_interrupt(USB_INTRRXE, endpoint, false);
}

static void read_events(unsigned bus, unsigned tx, unsigned rx, unsigned *bus_flags,
                        unsigned *tx_flags, unsigned *rx_flags)
{
    critical_enter();
    *bus_flags = usb_read(bus);
    *tx_flags = read_pair(tx);
    *rx_flags = read_pair(rx);
    local_irq_enable();
}

/* Read the latched events before sampling the interrupt enable masks. */
void usb_read_intr(uint8_t port, unsigned *bus, unsigned *tx, unsigned *rx)
{
    (void)port;
    read_events(USB_INTRUSB, USB_INTRTX, USB_INTRRX, bus, tx, rx);
}

void usb_read_intre(uint8_t port, unsigned *bus, unsigned *tx, unsigned *rx)
{
    (void)port;
    read_events(USB_INTRUSBE, USB_INTRTXE, USB_INTRRXE, bus, tx, rx);
}
