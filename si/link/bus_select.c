#include "driver/br23.h"
#include "driver/spi.h"
#include "link/bus_port.h"
#include "link/bus_state.h"
#include "link/exchange.h"
#include <string.h>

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
