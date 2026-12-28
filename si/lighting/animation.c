#include "lighting/animation.h"
#include "lighting/led.h"
#include "driver/spi_regs.h"
#include "system/semaphore.h"
#include "system/task.h"
#include "reconstruction/ram.h"
#include <string.h>

void animation_load_header(void)
{
    const Pattern *pattern = &controller.active_pattern;
    Playback *play = &controller.playback;
    play->current = pattern->first;
    play->last = pattern->last;
    play->interval = pattern->interval * 10;
    play->brightness = pattern->brightness;
    play->flags = pattern->flags;
    controller.animation_tick = 0;
}

static void start_playback(AnimationMode mode, AnimationPhase phase)
{
    controller.animation_mode = mode;
    controller.phase = phase;
}

void animation_select(AnimationBank bank, AnimationMode mode)
{
    /* This tests the byte stored as the bank number. The separate bounds check
     * on the full argument below protects the table lookup. */
    if (!animation_bank_valid(bank))
        return;
    Pattern *active = &controller.active_pattern;
    if (controller.bank == bank &&
        (bank != PROFILE || !memcmp(active, &patterns[PROFILE], sizeof *active)))
        return;

    /* Only one successor is remembered during a one-shot animation. */
    if (controller.phase == FINISHING) {
        controller.next_bank = bank;
        controller.bank_pending = 1;
        return;
    }
    controller.bank = bank;
    memcpy(active, bank < BANK_COUNT ? &patterns[bank] : &patterns[PROFILE], sizeof *active);
    animation_load_header();
    if (mode == ANIMATION_ONCE)
        start_playback(mode, FINISHING);
    else
        start_playback(mode, PLAYING);
}

void animation_loop(AnimationBank bank)
{
    animation_select(bank, ANIMATION_LOOP);
}

void led_start(void)
{
    enum { LED_PRIORITY = 3 };
    spi_open(SPI_LEDS);
    spi_write_byte(SPI2, 0);
    task_delay(1);
    interrupt_register(IRQ_SPI2, LED_PRIORITY, led_irq);
    semaphore_create(&controller.led_ready, 1);
    animation_loop(BANK_OFF);
}
