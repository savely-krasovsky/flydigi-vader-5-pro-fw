#include "link/bus_port.h"
#include "driver/br23.h"
#include "driver/spi.h"
#include "link/exchange.h"
#include "reconstruction/ram.h"
#include <string.h>

/* Main drives MOSI as a GPIO during chip select setup. Low starts a
 * request and its reply. High clocks out just the latest input report. */
#pragma code_seg(".text.buttons_trigger")
void bus_select(void)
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

#pragma code_seg()
