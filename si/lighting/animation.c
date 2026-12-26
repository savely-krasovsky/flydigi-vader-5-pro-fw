#include "lighting/animation.h"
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

void animation_select(AnimationBank bank, AnimationMode mode)
{
    /* SI checks the byte stored as the bank number. The separate bounds
     * check on the full argument below protects the table lookup. */
    if ((uint8_t)bank >= BANK_COUNT)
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
    memcpy(active, &patterns[bank < BANK_COUNT ? bank : PROFILE], sizeof *active);
    animation_load_header();
    controller.animation_mode = mode;
    controller.phase = mode == ANIMATION_ONCE ? FINISHING : PLAYING;
}

void animation_loop(AnimationBank bank)
{
    animation_select(bank, ANIMATION_LOOP);
}

void animation_upload(const uint8_t *data, uint16_t size)
{
    Pattern *profile = &patterns[PROFILE];
    if (size != sizeof *profile || !memcmp(profile, data, size))
        return;
    memcpy(profile, data, size);
    if (controller.bank == PROFILE)
        animation_loop(PROFILE);
}
