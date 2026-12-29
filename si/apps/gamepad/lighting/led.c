#include "apps/gamepad/lighting/led.h"
#include "driver/spi.h"
#include "kernel/semaphore.h"
#include "apps/gamepad/lighting/animation.h"
#include "apps/gamepad/lighting/patterns.h"
#include "apps/gamepad/lighting/player.h"
#include "system/os/os_api.h"
#include <string.h>

enum {
    SPI_LEDS = SPI_BUS2,
    CHANNEL_BITS = 8,
    PULSE_ZERO = 0xc0,
    PULSE_ONE = 0xfc,
    PULSE_COUNT = LED_COUNT * sizeof(LedColor) * CHANNEL_BITS,
    LED_HZ = 8000000
};

/* The SPI engine requires a word-aligned base. The last low byte is
 * outside the encoded pixels and is part of every transfer. */
static _Alignas(uint32_t) uint8_t led_dma[PULSE_COUNT + 1];

/* One SPI byte per LED bit, most significant bit first. */
static void encode_channel(uint8_t out[CHANNEL_BITS], uint8_t value)
{
    out[0] = value & 0x80 ? PULSE_ONE : PULSE_ZERO;
    out[1] = value & 0x40 ? PULSE_ONE : PULSE_ZERO;
    out[2] = value & 0x20 ? PULSE_ONE : PULSE_ZERO;
    out[3] = value & 0x10 ? PULSE_ONE : PULSE_ZERO;
    out[4] = value & 0x08 ? PULSE_ONE : PULSE_ZERO;
    out[5] = value & 0x04 ? PULSE_ONE : PULSE_ZERO;
    out[6] = value & 0x02 ? PULSE_ONE : PULSE_ZERO;
    out[7] = value & 0x01 ? PULSE_ONE : PULSE_ZERO;
}

void led_start(void)
{
    enum { LED_PRIORITY = 3 };
    spi_open(SPI_LEDS);
    /* Continue setting up the strip even if the first low byte times out. */
    (void)spi_send_byte(SPI_LEDS, 0);
    os_time_dly(1);
    interrupt_register(IRQ_SPI2, LED_PRIORITY, led_irq);
    semaphore_create(&player.led_ready, 1);
    animation_loop(BANK_OFF);
}

void led_submit(void)
{
    /* Expand before waiting. The in-flight transfer owns led_dma until
     * the completion interrupt posts the semaphore. */
    uint8_t pulses[sizeof player.leds][CHANNEL_BITS];
    const uint8_t *channels = (const uint8_t *)player.leds;
    for (unsigned i = 0; i < sizeof player.leds; ++i)
        encode_channel(pulses[i], channels[i]);
    (void)semaphore_wait(&player.led_ready, 0);
    spi_interrupt(SPI_LEDS, true);
    memcpy(led_dma, pulses, sizeof pulses);
    led_dma[PULSE_COUNT] = 0;
    spi_set_rate(SPI_LEDS, LED_HZ);
    spi_dma(SPI_LEDS, led_dma, sizeof led_dma, SPI_TRANSMIT);
}

/* Dock colours arrive in strip order, already suitable for the LEDs. */
void led_upload(const uint8_t *data, uint16_t size)
{
    if (size != sizeof player.leds)
        return;
    memcpy(player.leds, data, size);
    led_submit();
}

INTERRUPT void led_irq(void)
{
    if (!spi_pending(SPI_LEDS))
        return;
    spi_interrupt(SPI_LEDS, false);
    spi_ack(SPI_LEDS);
    semaphore_post(&player.led_ready);
}
