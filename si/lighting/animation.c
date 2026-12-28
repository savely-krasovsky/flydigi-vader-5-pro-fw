#include "lighting/animation.h"
#include "driver/spi_regs.h"
#include "kernel/semaphore.h"
#include "kernel/task.h"
#include "lighting/led.h"
#include "lighting/pattern_state.h"
#include "lighting/player.h"
#include <string.h>

Player player;

void animation_load_header(void)
{
    const Pattern *pattern = &player.pattern;
    Playback *play = &player.playback;
    play->current = pattern->first;
    play->last = pattern->last;
    play->interval = pattern->interval * 10;
    play->brightness = pattern->brightness;
    play->flags = pattern->flags;
    player.tick = 0;
}

static void start_playback(AnimationMode mode, AnimationPhase phase)
{
    player.mode = mode;
    player.phase = phase;
}

void animation_select(AnimationBank bank, AnimationMode mode)
{
    /* This tests the byte stored as the bank number. The separate bounds check
     * on the full argument below protects the table lookup. */
    if (!animation_bank_valid(bank))
        return;
    Pattern *active = &player.pattern;
    if (player.bank == bank &&
        (bank != PROFILE || !memcmp(active, &patterns[PROFILE], sizeof *active)))
        return;

    /* Only one successor is remembered during a one-shot animation. */
    if (player.phase == FINISHING) {
        player.next_bank = bank;
        player.bank_pending = 1;
        return;
    }
    player.bank = bank;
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
    semaphore_create(&player.led_ready, 1);
    animation_loop(BANK_OFF);
}

unsigned animation_bank(void)
{
    return player.bank;
}
