#include "link/bus.h"
#include "base/state.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "driver/port_wkup.h"
#include "driver/spi.h"
#include "link/board.h"
#include "link/bus_port.h"
#include "link/command.h"
#include "link/exchange.h"
#include "link/frame.h"
#include "link/wire.h"
#include <string.h>

enum { SPI_MAIN = SPI_BUS1 };

/* The phase of the transfer, and the calls for a frame that bus_start sets.
 * Nothing calls stage, which only tells that the bus has started. */
MODULE_STATE struct {
    volatile BusPhase transfer;
    FrameResult (*report)(void);
    void (*receive)(const Frame *, unsigned);
    void (*stage)(const void *, unsigned);
} bus_state;

/* The request of Main, and what the bus sends next. BR23 rejects DMA
 * addresses that are not word aligned, and Frame itself has byte alignment
 * because it describes data on the wire. */
MODULE_STATE _Alignas(uint32_t) Frame main_rx;
MODULE_STATE _Alignas(uint32_t) Frame main_tx;

Frame *bus_staged(void)
{
    return &main_tx;
}

bool bus_started(void)
{
    return bus_state.stage != NULL;
}

INTERRUPT void bus_dma_irq(void)
{
    if (!spi_get_pending(SPI_MAIN))
        return;
    spi_clear_pending(SPI_MAIN);
    if (bus_state.transfer == BUS_REQUEST) {
        if (main_rx.sync[0] != SYNC_FIRST || main_rx.sync[1] != SYNC_SECOND) {
            bus_finish();
            return;
        }
        memset(&main_tx, 0, sizeof main_tx);
        if (bus_state.receive)
            command_receive(&main_rx, sizeof main_rx);
        memset(&main_rx, 0, sizeof main_rx);
        bus_state.transfer = BUS_REPLY;
        spi_dma_set_addr_for_isr(SPI_MAIN, &main_tx, sizeof main_tx, SPI_TRANSMIT);
    } else if (bus_state.transfer == BUS_REPLY || bus_state.transfer == BUS_POLL)
        bus_finish();
}

void bus_finish(void)
{
    spi_set_ie(SPI_MAIN, false);
    spi_disable(SPI_MAIN);
    GPIO_C->direction |= MISO;
    bus_state.transfer = BUS_IDLE;
}

/* Main drives MOSI as a GPIO during chip select setup. Low starts a
 * request and its reply. High clocks out just the latest input report. */
void bus_select(void)
{
    if (GPIO_C->input & CHIP_SELECT) {
        if (bus_state.transfer != BUS_IDLE)
            bus_finish();
        return;
    }
    GPIO_C->direction &= ~MISO;
    spi_enable(SPI_MAIN);
    spi_set_ie(SPI_MAIN, true);
    if (!(GPIO_C->input & MOSI)) {
        bus_state.transfer = BUS_REQUEST;
        memset(&main_rx, 0, sizeof main_rx);
        spi_dma_set_addr_for_isr(SPI_MAIN, &main_rx, sizeof main_rx, SPI_RECEIVE);
    } else {
        bus_state.transfer = BUS_POLL;
        if (bus_state.report)
            exchange_report();
        spi_dma_set_addr_for_isr(SPI_MAIN, &main_tx, sizeof main_tx, SPI_TRANSMIT);
    }
}

void bus_start(void)
{
    board_start();
    exchange_start();
    bus_state.stage = frame_stage;
    memset(&main_rx, 0, sizeof main_rx);
    memset(&main_tx, 0, sizeof main_tx);
    spi_open(SPI_MAIN);
    interrupt_register(IRQ_SPI1, BUS_PRIORITY, bus_dma_irq);
    spi_set_ie(SPI_MAIN, false);
    spi_disable(SPI_MAIN);
    GPIO_C->direction |= MISO;

    GPIO_C->pulldown &= ~CHIP_SELECT;
    GPIO_C->pullup |= CHIP_SELECT;
    GPIO_C->direction |= CHIP_SELECT;
    GPIO_C->digital |= CHIP_SELECT;
    port_wkup_interrupt_init(CHIP_SELECT_PIN, PORT_WKUP_BOTH, bus_select);
    bus_state.receive = command_receive;
    bus_state.report = exchange_report;
}
