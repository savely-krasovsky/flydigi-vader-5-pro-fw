#include "link/bus.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "driver/spi.h"
#include "link/command.h"
#include "link/exchange.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include <string.h>

enum {
    CHIP_SELECT = 1u << 2,
    MOSI = 1u << 3,
    MISO = 1u << 5,
    WAKE_CHANNEL = 1u,
    PIN_MASK = 63,
    BUS_PRIORITY = 3
};

/* BR23 rejects DMA addresses that are not word aligned. Frame itself
 * has byte alignment because it also describes on-wire data. */
static _Alignas(uint32_t) Frame main_rx;
_Alignas(uint32_t) Frame main_tx;

static void bus_finish(void)
{
    spi_interrupt(SPI_MAIN, false);
    spi_disable(SPI_MAIN);
    GPIO_C->direction |= MISO;
    controller.transfer = BUS_IDLE;
}

/* Main drives MOSI as a GPIO during chip select setup. Low starts a
 * request and its reply. High clocks out just the latest input report. */
static void bus_select(void)
{
    if (GPIO_C->input & CHIP_SELECT) {
        if (controller.transfer != BUS_IDLE)
            bus_finish();
        return;
    }
    GPIO_C->direction &= ~MISO;
    spi_enable(SPI_MAIN);
    spi_interrupt(SPI_MAIN, true);
    if (!(GPIO_C->input & MOSI)) {
        controller.transfer = BUS_REQUEST;
        memset(&main_rx, 0, sizeof main_rx);
        spi_dma(SPI_MAIN, &main_rx, sizeof main_rx, SPI_RECEIVE);
    } else {
        controller.transfer = BUS_POLL;
        if (controller.report)
            exchange_report();
        spi_dma(SPI_MAIN, &main_tx, sizeof main_tx, SPI_TRANSMIT);
    }
}

static INTERRUPT void bus_dma_irq(void)
{
    if (!spi_pending(SPI_MAIN))
        return;
    spi_ack(SPI_MAIN);
    if (controller.transfer == BUS_REQUEST) {
        if (main_rx.sync[0] != SYNC_FIRST || main_rx.sync[1] != SYNC_SECOND) {
            bus_finish();
            return;
        }
        memset(&main_tx, 0, sizeof main_tx);
        if (controller.receive)
            command_receive(&main_rx, sizeof main_rx);
        memset(&main_rx, 0, sizeof main_rx);
        controller.transfer = BUS_REPLY;
        spi_dma(SPI_MAIN, &main_tx, sizeof main_tx, SPI_TRANSMIT);
    } else if (controller.transfer == BUS_REPLY || controller.transfer == BUS_POLL)
        bus_finish();
}

static INTERRUPT void bus_port_irq(void)
{
    if (!(WAKEUP->pending & WAKE_CHANNEL))
        return;
    WAKEUP->clear |= WAKE_CHANNEL;
    if (controller.on_select)
        bus_select();
    if (!controller.both_edges || !controller.select_enabled)
        return;

    /* Arm the opposite edge only after dispatching this one. */
    WAKEUP->clear |= WAKE_CHANNEL;
    if (WAKEUP->edge & WAKE_CHANNEL) {
        WAKEUP->edge &= ~WAKE_CHANNEL;
        gpio_pullup(PC(2), false);
        gpio_pulldown(PC(2), true);
    } else {
        WAKEUP->edge |= WAKE_CHANNEL;
        gpio_pullup(PC(2), true);
        gpio_pulldown(PC(2), false);
    }
}

void bus_start(void)
{
    enum { PAIRING_INITIAL = 3 };
    board.pairing = PAIRING_INITIAL;
    board.left = board.right = 0;
    memset(&controller.sample, 0, sizeof controller.sample);
    controller.stage = frame_stage;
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
    controller.select_enabled = 0;
    WAKEUP->enable &= ~WAKE_CHANNEL;
    GPIO_C->digital |= CHIP_SELECT;
    GPIO_C->direction |= CHIP_SELECT;
    WAKEUP->edge |= WAKE_CHANNEL;
    GPIO_C->pullup |= CHIP_SELECT;
    GPIO_C->pulldown &= ~CHIP_SELECT;
    controller.both_edges = 1;
    controller.on_select = bus_select;
    interrupt_register(IRQ_PORT, BUS_PRIORITY, bus_port_irq);
    INPUT_MAP &= ~PIN_MASK;
    INPUT_MAP |= PC(2);
    WAKEUP->clear |= WAKE_CHANNEL;
    WAKEUP->enable |= WAKE_CHANNEL;
    controller.select_enabled = 1;
    controller.receive = command_receive;
    controller.report = exchange_report;
}
