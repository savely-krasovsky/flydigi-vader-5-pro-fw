#include "driver/br23.h"
#include "driver/gpio.h"
#include "driver/spi.h"
#include "link/board.h"
#include "link/board_state.h"
#include "link/bus_port.h"
#include "link/bus_state.h"
#include "link/command.h"
#include "link/exchange.h"
#include <string.h>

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
    INPUT_MAP |= PC(2);
    WAKEUP->clear |= WAKE_CHANNEL;
    WAKEUP->enable |= WAKE_CHANNEL;
    bus_state.select_enabled = 1;
    bus_state.receive = command_receive;
    bus_state.report = exchange_report;
}
