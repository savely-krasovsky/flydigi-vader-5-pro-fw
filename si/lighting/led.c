#include "lighting/led.h"
#include "driver/spi.h"
#include "lighting/animation.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/semaphore.h"
#include "system/services.h"
#include <string.h>

enum {
    CHANNEL_BITS = 8,
    PULSE_ZERO = 0xc0,
    PULSE_ONE = 0xfc,
    PULSE_COUNT = LED_COUNT * sizeof(LedColor) * CHANNEL_BITS,
    LED_HZ = 8000000,
    LED_PRIORITY = 3
};

/* The SPI engine requires a word-aligned base. The last low byte is
 * outside the encoded pixels and is part of every transfer. */
static _Alignas(uint32_t) uint8_t led_dma[PULSE_COUNT + 1];

void led_submit(void)
{
    /* Expand before waiting. The in-flight transfer owns led_dma until
     * the completion interrupt posts the semaphore. */
    uint8_t pulses[PULSE_COUNT];
    const uint8_t *channels = (const uint8_t *)controller.leds;
    for (unsigned i = 0; i < sizeof controller.leds; i++) {
        uint8_t value = channels[i];
        for (unsigned bit = 0; bit < CHANNEL_BITS; bit++)
            pulses[CHANNEL_BITS * i + bit] = value & (0x80u >> bit) ? PULSE_ONE : PULSE_ZERO;
    }
    (void)semaphore_wait(&controller.led_ready, 0);
    spi_interrupt(SPI_LEDS, true);
    memcpy(led_dma, pulses, sizeof pulses);
    led_dma[PULSE_COUNT] = 0;
    spi_set_rate(SPI_LEDS, LED_HZ);
    spi_dma(SPI_LEDS, led_dma, sizeof led_dma, SPI_TRANSMIT);
}

/* Dock colours arrive in strip order, already suitable for the LEDs. */
void led_upload(const uint8_t *data, uint16_t size)
{
    if (size != sizeof controller.leds)
        return;
    memcpy(controller.leds, data, size);
    led_submit();
}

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
