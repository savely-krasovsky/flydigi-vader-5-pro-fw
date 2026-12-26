#include "lighting/led.h"
#include "driver/spi.h"
#include "lighting/animation.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/semaphore.h"
#include "system/task.h"

enum { LED_PRIORITY = 3 };

static INTERRUPT void led_irq(void)
{
    if (!spi_pending(SPI_LEDS))
        return;
    spi_interrupt(SPI_LEDS, false);
    spi_ack(SPI_LEDS);
    semaphore_post(&controller.led_ready);
}

void led_start(void)
{
    spi_open(SPI_LEDS);
    spi_write_byte(SPI_LEDS, 0);
    task_delay(1);
    interrupt_register(IRQ_SPI2, LED_PRIORITY, led_irq);
    semaphore_create(&controller.led_ready, 1);
    animation_loop(BANK_OFF);
}
