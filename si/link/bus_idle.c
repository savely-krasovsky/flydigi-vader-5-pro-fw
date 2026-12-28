#include "link/bus_port.h"
#include "driver/br23.h"
#include "driver/spi.h"
#include "reconstruction/ram.h"

void bus_finish(void)
{
    spi_interrupt(SPI_MAIN, false);
    spi_disable(SPI_MAIN);
    GPIO_C->direction |= MISO;
    controller.transfer = BUS_IDLE;
}
