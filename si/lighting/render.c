#include "lighting/render.h"
#include "lighting/animation.h"
#include "lighting/led.h"
#include "reconstruction/startup.h"
#include "reconstruction/ram.h"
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

static void load_start(uint8_t current, unsigned brightness)
{
    const Color *frame = controller.active_pattern.frames[current];

    for (unsigned i = 0; i < LED_COUNT; i++) {
        Color *out = &controller.blend_start[i];
        out->red = frame[i].red * brightness / 100;
        out->green = frame[i].green * brightness / 100;
        out->blue = frame[i].blue * brightness / 100;
    }
}

static void load_end(unsigned next, unsigned last, unsigned brightness)
{
    /* The interpolation endpoint wraps to zero, even for banks with a
     * nonzero starting frame. */
    uint8_t following = next % (last + 1);
    const Color *frame = controller.active_pattern.frames[following];

    for (unsigned i = 0; i < LED_COUNT; i++) {
        Color *out = &controller.blend_end[i];
        out->red = frame[i].red * brightness / 100;
        out->green = frame[i].green * brightness / 100;
        out->blue = frame[i].blue * brightness / 100;
    }
}

static void advance(void)
{
    Playback *play = &controller.playback;
    uint8_t current = play->current;
    unsigned brightness = play->brightness;
    load_start(current, brightness);

    uint8_t last = play->last;
    unsigned next = current + 1;
    load_end(next, last, brightness);

    /* The cursor itself wraps to the first frame in the header. */
    play->current = next;
    if (play->current > last) {
        play->current = controller.active_pattern.first;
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
        const Pattern *source =
            bank < BANK_COUNT ? &startup.patterns[bank] : &startup.patterns[PROFILE];
        memcpy(&controller.active_pattern, source, sizeof controller.active_pattern);
        animation_load_header();
        controller.animation_mode = ANIMATION_LOOP;
        controller.phase = PLAYING;
    }

    /* While docked, command 33 owns the strip. */
    if (startup.board.display.mode == DISPLAY_DOCK)
        return;
    blend();
    if (++controller.animation_tick >= controller.playback.interval) {
        controller.animation_tick = 0;
        advance();
    }

    for (unsigned i = 0; i < LED_COUNT; i++) {
        controller.leds[i].green = controller.rendered[i].green;
        controller.leds[i].red = controller.rendered[i].red;
        controller.leds[i].blue = controller.rendered[i].blue;
    }
    led_submit();
}
