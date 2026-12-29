/* Only linked by check-sdk-spi-driver. The stock SPI driver calls these
 * GPIO operations for their side effects and ignores the return value. */
#include <asm/cpu.h>
#include "driver/gpio.h"
#include "driver/p33.h"
#include "driver/spi_regs.h"
#include "kernel/fault.h"

_Static_assert(SPI_MAX_IO_GROUP == 2, "Expected the two BR23 SPI groups");

/* The older ASSERT macro also links the release-mode reset path. */
void p33_soft_reset(void)
{
    p33_reset();
}

int gpio_set_direction(unsigned pin, unsigned input)
{
    gpio_direction(pin, input);
    return 0;
}

int gpio_set_die(unsigned pin, int enabled)
{
    gpio_digital(pin, enabled);
    return 0;
}

int gpio_set_pull_up(unsigned pin, int enabled)
{
    gpio_pullup(pin, enabled);
    return 0;
}

int gpio_set_pull_down(unsigned pin, int enabled)
{
    gpio_pulldown(pin, enabled);
    return 0;
}

/* SI releases MISO between transactions. JieLi keeps the gate macros
 * private and spi_close would tear down the pin configuration as well. */
static Spi *port(int device)
{
    static Spi *const ports[] = {SPI0, SPI1, SPI2};
    if ((unsigned)device >= SPI_COUNT)
        cpu_assert_debug();
    return ports[device];
}

void spi_disable(int device)
{
    port(device)->control &= ~SPI_ENABLE;
}

void spi_enable(int device)
{
    port(device)->control |= SPI_ENABLE;
}
