#include "link/bus_port.h"
#include "driver/br23.h"
#include "driver/spi.h"
#include "reconstruction/ram.h"

/* Main's chip-select handler tail-branches here across the input
 * sampler and frame builder. Keep the entire path with the RTC read. */
#pragma code_seg(".text.buttons_trigger")
void bus_finish(void)
{
    spi_interrupt(SPI_MAIN, false);
    spi_disable(SPI_MAIN);
    GPIO_C->direction |= MISO;
    controller.transfer = BUS_IDLE;
}

#pragma code_seg()
