#include "lighting/render.h"
#include "lighting/animation.h"
#include "lighting/led.h"
#include "link/board.h"
#include "reconstruction/ram.h"
#include <stdbool.h>
#include <string.h>

static uint8_t clamp_channel(int value)
{
    if (value < 0)
        return 0;
    if (value > UINT8_MAX)
        return UINT8_MAX;
    return value;
}

static void blend(void)
{
    int interval = controller.playback.interval;
    int tick = controller.animation_tick;
    if (interval == 0)
        interval = 1;

    /* Divide the signed difference before adding the starting value.
     * When fading down this rounds towards the starting colour. */
    for (unsigned i = 0; i < LED_COUNT; i++) {
        const Color *from = &controller.blend_start[i];
        const Color *to = &controller.blend_end[i];
        Color *pixel = &controller.rendered[i];
        pixel->red = clamp_channel(from->red + (to->red - from->red) * tick / interval);
        pixel->green = clamp_channel(from->green + (to->green - from->green) * tick / interval);
        pixel->blue = clamp_channel(from->blue + (to->blue - from->blue) * tick / interval);
    }
}

static void scale(Color *out, const Color *frame, unsigned brightness)
{
    for (unsigned i = 0; i < LED_COUNT; i++) {
        out[i].red = frame[i].red * brightness / 100;
        out[i].green = frame[i].green * brightness / 100;
        out[i].blue = frame[i].blue * brightness / 100;
    }
}

static void advance(void)
{
    Playback *play = &controller.playback;
    const Pattern *pattern = &controller.active_pattern;
    unsigned next = play->current + 1;
    scale(controller.blend_start, pattern->frames[play->current], play->brightness);
    /* The interpolation endpoint wraps to zero. The cursor wraps to
     * the first frame in the header, which need not be zero. */
    scale(controller.blend_end, pattern->frames[next % (play->last + 1)], play->brightness);
    play->current = next;
    if (play->current > play->last) {
        play->current = pattern->first;
        if (controller.phase == FINISHING)
            controller.phase = WAITING_FOR_BANK;
    }
}

void render_tick(void)
{
    if (controller.phase == WAITING_FOR_BANK) {
        if (!controller.bank_pending)
            return;
        uint8_t bank = controller.next_bank;
        controller.bank = bank;
        controller.bank_pending = 0;
        memcpy(&controller.active_pattern, &patterns[bank < BANK_COUNT ? bank : PROFILE],
               sizeof controller.active_pattern);
        animation_load_header();
        controller.animation_mode = ANIMATION_LOOP;
        controller.phase = PLAYING;
    }

    /* While docked, command 33 owns the strip. */
    if (board.display.mode == DISPLAY_DOCK)
        return;
    blend();
    if (++controller.animation_tick >= controller.playback.interval) {
        controller.animation_tick = 0;
        advance();
    }

    for (unsigned i = 0; i < LED_COUNT; i++) {
        Color color = controller.rendered[i];
        controller.leds[i] = (LedColor){color.green, color.red, color.blue};
    }
    led_submit();
}
