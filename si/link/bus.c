#include "link/bus_port.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "driver/spi.h"
#include "link/command.h"
#include "link/board.h"
#include "reconstruction/ram.h"
#include <string.h>

/* BR23 rejects DMA addresses that are not word aligned. Frame itself
 * has byte alignment because it also describes on-wire data. */
_Alignas(uint32_t) Frame main_rx;
_Alignas(uint32_t) Frame main_tx;

INTERRUPT void bus_dma_irq(void)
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

INTERRUPT void bus_port_irq(void)
{
    if (!(WAKEUP->pending & WAKE_CHANNEL))
        return;
    WAKEUP->clear |= WAKE_CHANNEL;
    if (controller.on_select)
        bus_select();

    /* The callback can disarm the channel. Only a dual-edge source
     * has a pin whose bias must follow the next edge. */
    uint8_t enabled = controller.select_enabled;
    int pin = controller.both_edges ? PC(2) : -1;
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
