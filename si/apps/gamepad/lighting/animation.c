#include "apps/gamepad/lighting/animation.h"
#include "apps/gamepad/lighting/pattern_state.h"
#include "apps/gamepad/lighting/player.h"
#include <string.h>

/* The renderer ticks in one unit of Pattern.interval. */
enum { INTERVAL_TICKS = 10 };

Player player;

void animation_load_header(void)
{
    const Pattern *pattern = &player.pattern;
    Playback *play = &player.playback;
    play->current = pattern->first;
    play->last = pattern->last;
    play->interval = pattern->interval * INTERVAL_TICKS;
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

unsigned animation_bank(void)
{
    return player.bank;
}
