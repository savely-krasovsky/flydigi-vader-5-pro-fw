#include "link/bus_port.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "driver/spi.h"
#include "link/command.h"
#include "link/exchange.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"
#include <string.h>

void bus_start(void)
{
    startup.board.pairing = PAIRING_INITIAL;
    startup.board.left = 0;
    startup.board.right = 0;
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
