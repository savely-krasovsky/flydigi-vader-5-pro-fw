#include "lighting/render.h"
#include "base/state.h"
#include "lighting/animation.h"
#include "lighting/led.h"
#include "lighting/pattern_state.h"
#include "lighting/patterns.h"
#include "lighting/player.h"
#include <string.h>

MODULE_STATE struct {
    Color blend_start[LED_COUNT];
    Color blend_end[LED_COUNT];
    Color rendered[LED_COUNT];
} frame_colors;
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
    int interval = player.playback.interval;
    int tick = player.tick;
    if (interval == 0)
        interval = 1;

    /* Divide the signed difference before adding the starting value.
     * When fading down this rounds towards the starting colour. */
    for (unsigned i = 0; i < LED_COUNT; i++) {
        const Color *from = &frame_colors.blend_start[i];
        const Color *to = &frame_colors.blend_end[i];
        Color *pixel = &frame_colors.rendered[i];
        pixel->red = clamp_channel(from->red + (to->red - from->red) * tick / interval);
        pixel->green = clamp_channel(from->green + (to->green - from->green) * tick / interval);
        pixel->blue = clamp_channel(from->blue + (to->blue - from->blue) * tick / interval);
    }
}

static void load_start(uint8_t current, unsigned brightness)
{
    const Color *frame = player.pattern.frames[current];

    for (unsigned i = 0; i < LED_COUNT; i++) {
        Color *out = &frame_colors.blend_start[i];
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
    const Color *frame = player.pattern.frames[following];

    for (unsigned i = 0; i < LED_COUNT; i++) {
        Color *out = &frame_colors.blend_end[i];
        out->red = frame[i].red * brightness / 100;
        out->green = frame[i].green * brightness / 100;
        out->blue = frame[i].blue * brightness / 100;
    }
}

static void advance(void)
{
    Playback *play = &player.playback;
    uint8_t current = play->current;
    unsigned brightness = play->brightness;
    load_start(current, brightness);

    uint8_t last = play->last;
    unsigned next = current + 1;
    load_end(next, last, brightness);

    /* The cursor itself wraps to the first frame in the header. */
    play->current = next;
    if (play->current > last) {
        play->current = player.pattern.first;
        if (player.phase == FINISHING)
            player.phase = WAITING_FOR_BANK;
    }
}

void render_tick(void)
{
    if (player.phase == WAITING_FOR_BANK) {
        if (!player.bank_pending)
            return;
        uint8_t bank = player.next_bank;
        player.bank = bank;
        player.bank_pending = 0;
        const Pattern *source = bank < BANK_COUNT ? &patterns[bank] : &patterns[PROFILE];
        memcpy(&player.pattern, source, sizeof player.pattern);
        animation_load_header();
        player.mode = ANIMATION_LOOP;
        player.phase = PLAYING;
    }

    if (leds_borrowed())
        return;
    blend();
    if (++player.tick >= player.playback.interval) {
        player.tick = 0;
        advance();
    }

    for (unsigned i = 0; i < LED_COUNT; i++) {
        player.leds[i].green = frame_colors.rendered[i].green;
        player.leds[i].red = frame_colors.rendered[i].red;
        player.leds[i].blue = frame_colors.rendered[i].blue;
    }
    led_submit();
}
