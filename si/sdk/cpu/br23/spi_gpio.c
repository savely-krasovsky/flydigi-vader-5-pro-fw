#include "base/jieli.h"
#include "driver/p33.h"
#include "driver/spi.h"
#include "kernel/fault.h"

_Static_assert(SPI_MAX_IO_GROUP == 2, "Expected the two BR23 SPI groups");

/* The older ASSERT macro also links the release-mode reset path. */
void p33_soft_reset(void)
{
    p33_reset();
}

enum { SPI_ENABLE = 1u << 0 };

/* SI releases MISO between transactions. JieLi keeps the gate macros
 * private and spi_close would tear down the pin configuration as well. */
static JL_SPI_TypeDef *port(int device)
{
    static JL_SPI_TypeDef *const ports[] = {JL_SPI0, JL_SPI1, JL_SPI2};
    if ((unsigned)device >= SPI_MAX_HW_NUM)
        cpu_assert_debug();
    return ports[device];
}

void spi_disable(int device)
{
    port(device)->CON &= ~SPI_ENABLE;
}

void spi_enable(int device)
{
    port(device)->CON |= SPI_ENABLE;
}
