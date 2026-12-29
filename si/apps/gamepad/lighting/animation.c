#include "lighting/animation.h"
#include "base/state.h"
#include "lighting/led.h"
#include <string.h>

/* Calls of render_tick() in one unit of Pattern.interval. */
enum { INTERVAL_TICKS = 10 };

typedef enum { PLAYING, FINISHING, WAITING_FOR_BANK } AnimationPhase;

typedef struct {
    uint8_t current, last;
    uint16_t interval;
    uint8_t brightness, flags;
} Playback;

_Static_assert(sizeof(Playback) == 6 && offsetof(Playback, interval) == 2, "animation clock");
_Static_assert(offsetof(Playback, brightness) == 4, "animation scale");

/* What the strip plays. */
MODULE_STATE struct {
    uint8_t bank;
    uint8_t next_bank;
    uint8_t bank_pending;
    AnimationMode mode;
    AnimationPhase phase;
    uint16_t tick;
    Pattern pattern;
    Playback playback;
} player;

/* The two frames between which the strip fades, and the frame it shows. */
MODULE_STATE struct {
    Color blend_start[LED_COUNT];
    Color blend_end[LED_COUNT];
    Color rendered[LED_COUNT];
} frame_colors;

static void load_header(void)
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
    /* This tests the byte stored as the bank number. patterns_bank() checks
     * the full argument again before the table lookup. */
    if (!animation_bank_valid(bank))
        return;
    Pattern *active = &player.pattern;
    if (player.bank == bank &&
        (bank != PROFILE || !memcmp(active, patterns_bank(PROFILE), sizeof *active)))
        return;

    /* Only one successor is remembered during a one-shot animation. */
    if (player.phase == FINISHING) {
        player.next_bank = bank;
        player.bank_pending = 1;
        return;
    }
    player.bank = bank;
    memcpy(active, patterns_bank(bank), sizeof *active);
    load_header();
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

enum { FULL_BRIGHTNESS = 100 };

static uint8_t clamp_channel(int value)
{
    if (value < 0)
        return 0;
    if (value > UINT8_MAX)
        return UINT8_MAX;
    return (uint8_t)value;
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

/* Load a frame at the brightness of the pattern, in percent. */
static void load_frame(Color out[LED_COUNT], uint8_t index, unsigned brightness)
{
    const Color *frame = player.pattern.frames[index];

    for (unsigned i = 0; i < LED_COUNT; i++) {
        out[i].red = (uint8_t)(frame[i].red * brightness / FULL_BRIGHTNESS);
        out[i].green = (uint8_t)(frame[i].green * brightness / FULL_BRIGHTNESS);
        out[i].blue = (uint8_t)(frame[i].blue * brightness / FULL_BRIGHTNESS);
    }
}

static void advance(void)
{
    Playback *play = &player.playback;
    uint8_t current = play->current;
    unsigned brightness = play->brightness;
    load_frame(frame_colors.blend_start, current, brightness);

    uint8_t last = play->last;
    unsigned next = current + 1;
    /* The interpolation endpoint wraps to zero, even for banks with a
     * nonzero starting frame. */
    load_frame(frame_colors.blend_end, (uint8_t)(next % (last + 1)), brightness);

    /* The cursor itself wraps to the first frame in the header. */
    play->current = (uint8_t)next;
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
        memcpy(&player.pattern, patterns_bank(bank), sizeof player.pattern);
        load_header();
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

    led_show(frame_colors.rendered);
}
