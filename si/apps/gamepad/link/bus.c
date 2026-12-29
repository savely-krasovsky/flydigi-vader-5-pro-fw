#include "apps/gamepad/link/bus.h"
#include "include_lib/btstack/product.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "driver/spi.h"
#include "apps/gamepad/link/board.h"
#include "apps/gamepad/link/board_state.h"
#include "apps/gamepad/link/bus_port.h"
#include "apps/gamepad/link/bus_state.h"
#include "apps/gamepad/link/command.h"
#include "apps/gamepad/link/exchange.h"
#include <string.h>

enum { SPI_MAIN = SPI_BUS1 };

BusState bus_state;

/* BR23 rejects DMA addresses that are not word aligned. Frame itself
 * has byte alignment because it also describes on-wire data. */
_Alignas(uint32_t) Frame main_rx;
_Alignas(uint32_t) Frame main_tx;

INTERRUPT void bus_dma_irq(void)
{
    if (!spi_pending(SPI_MAIN))
        return;
    spi_ack(SPI_MAIN);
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
        spi_dma(SPI_MAIN, &main_tx, sizeof main_tx, SPI_TRANSMIT);
    } else if (bus_state.transfer == BUS_REPLY || bus_state.transfer == BUS_POLL)
        bus_finish();
}

INTERRUPT void bus_port_irq(void)
{
    if (!(WAKEUP->pending & WAKE_CHANNEL))
        return;
    WAKEUP->clear |= WAKE_CHANNEL;
    if (bus_state.on_select)
        bus_select();

    /* The callback can disarm the channel. Only a dual-edge source
     * has a pin whose bias must follow the next edge. */
    uint8_t enabled = bus_state.select_enabled;
    int pin = bus_state.both_edges ? CHIP_SELECT_PIN : -1;
    if (pin < 0 || !enabled)
        return;

    WAKEUP->clear |= WAKE_CHANNEL;
    if (WAKEUP->edge & WAKE_CHANNEL) {
        WAKEUP->edge &= ~WAKE_CHANNEL;
        gpio_pullup(pin, false);
        gpio_pulldown(pin, true);
    } else {
        WAKEUP->edge |= WAKE_CHANNEL;
        gpio_pullup(pin, true);
        gpio_pulldown(pin, false);
    }
}

void bus_finish(void)
{
    spi_interrupt(SPI_MAIN, false);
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
    spi_interrupt(SPI_MAIN, true);
    if (!(GPIO_C->input & MOSI)) {
        bus_state.transfer = BUS_REQUEST;
        memset(&main_rx, 0, sizeof main_rx);
        spi_dma(SPI_MAIN, &main_rx, sizeof main_rx, SPI_RECEIVE);
    } else {
        bus_state.transfer = BUS_POLL;
        if (bus_state.report)
            exchange_report();
        spi_dma(SPI_MAIN, &main_tx, sizeof main_tx, SPI_TRANSMIT);
    }
}

void bus_start(void)
{
    board.pairing = PAIRING_INITIAL;
    board.left = 0;
    board.right = 0;
    memset(&bus_state.sample, 0, sizeof bus_state.sample);
    bus_state.stage = frame_stage;
    memset(&main_rx, 0, sizeof main_rx);
    memset(&main_tx, 0, sizeof main_tx);
    spi_open(SPI_MAIN);
    interrupt_register(IRQ_SPI1, BUS_PRIORITY, bus_dma_irq);
    spi_interrupt(SPI_MAIN, false);
    spi_disable(SPI_MAIN);
    GPIO_C->direction |= MISO;

    GPIO_C->pulldown &= ~CHIP_SELECT;
    GPIO_C->pullup |= CHIP_SELECT;
    GPIO_C->direction |= CHIP_SELECT;
    GPIO_C->digital |= CHIP_SELECT;
    bus_state.select_enabled = 0;
    WAKEUP->enable &= ~WAKE_CHANNEL;
    GPIO_C->digital |= CHIP_SELECT;
    GPIO_C->direction |= CHIP_SELECT;
    WAKEUP->edge |= WAKE_CHANNEL;
    GPIO_C->pullup |= CHIP_SELECT;
    GPIO_C->pulldown &= ~CHIP_SELECT;
    bus_state.both_edges = 1;
    bus_state.on_select = bus_select;
    interrupt_register(IRQ_PORT, BUS_PRIORITY, bus_port_irq);
    INPUT_MAP &= ~PIN_MASK;
    INPUT_MAP |= CHIP_SELECT_PIN;
    WAKEUP->clear |= WAKE_CHANNEL;
    WAKEUP->enable |= WAKE_CHANNEL;
    bus_state.select_enabled = 1;
    bus_state.receive = command_receive;
    bus_state.report = exchange_report;
}
