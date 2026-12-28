#include "driver/br23.h"
#include "driver/spi.h"
#include "link/bus_port.h"
#include "link/bus_state.h"

void bus_finish(void)
{
    spi_interrupt(SPI_MAIN, false);
    spi_disable(SPI_MAIN);
    GPIO_C->direction |= MISO;
    bus_state.transfer = BUS_IDLE;
}
