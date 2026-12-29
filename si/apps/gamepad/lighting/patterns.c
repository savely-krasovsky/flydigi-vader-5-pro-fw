#include "lighting/patterns.h"
#include "lighting/animation.h"
#include <string.h>

#define RGB(r, g, b) ((Color){(r), (g), (b)})
#define RED          RGB(255, 0, 0)
#define WHITE        RGB(255, 255, 255)
#define AMBER        RGB(255, 80, 5)
#define BLUE         RGB(28, 90, 250)
#define GREEN        RGB(0, 170, 100)
#define ORANGE       RGB(255, 30, 0)
#define HIGHLIGHT    RGB(255, 74, 0)
#define CORAL        RGB(255, 54, 60)

/* The interval is in units of 10 ticks of the renderer, the level in
 * percent. */
#define TIMING(end, delay, level, style)                                                           \
    .format = PATTERN_FORMAT, .last = (end), .interval = (delay), .brightness = (level),           \
    .led_count = LED_COUNT, .gradient = (style), .mask = {[0 ... LED_COUNT - 1] = 255}

/* The LEDs of one frame. The strip is ten LEDs long, and those that are
 * not named stay dark. */
#define CENTER(c, first, last) {[(first)...(last)] = (c)}
#define SOLID(c)               CENTER(c, 0, 9)
#define BAR(c)                 CENTER(c, 2, 7)

/* The bar grows from the middle: four frames of a start animation. */
#define SWEEP(c) CENTER(c, 4, 5), CENTER(c, 3, 6), BAR(c), CENTER(c, 1, 8)

/* The orange sweep has a brighter pixel, first on the left and then
 * on the right. The charged version holds two extra dark frames. */
#define DRAGON_FULL                                                                                \
    {ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, HIGHLIGHT, ORANGE, ORANGE}
#define DRAGON_FRAMES                                                                              \
    CENTER(ORANGE, 4, 5), CENTER(ORANGE, 3, 6),                                                    \
        {[2] = HIGHLIGHT, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE},                                 \
        {[1] = ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, HIGHLIGHT, ORANGE}, DRAGON_FULL,    \
        DRAGON_FULL, DRAGON_FULL

/* PROFILE is writable. The other banks keep their power-on patterns. */
// clang-format off
static Pattern patterns[BANK_COUNT] = {
    /* The same moving gradient that Main decodes from its default LGHT record. */
    [PROFILE] = {
        TIMING(9, 4, 20, 1),
        .frames = {
             {{159, 0, 96}, {182, 0, 73}, {212, 0, 43}, {255, 0, 0}, {212, 42, 0},
              {182, 73, 0}, {159, 96, 0}, {142, 113, 0}, {128, 128, 0}, {113, 142, 0}},
             {{113, 0, 142}, {128, 0, 128}, {142, 0, 113}, {159, 0, 96}, {182, 0, 73},
              {212, 0, 43}, {255, 0, 0}, {212, 42, 0}, {182, 73, 0}, {159, 96, 0}},
             {{42, 0, 213}, {73, 0, 182}, {96, 0, 159}, {113, 0, 142}, {128, 0, 128},
              {142, 0, 113}, {159, 0, 96}, {182, 0, 73}, {212, 0, 43}, {255, 0, 0}},
             {{0, 73, 182}, {0, 43, 212}, {0, 0, 255}, {42, 0, 213}, {73, 0, 182},
              {96, 0, 159}, {113, 0, 142}, {128, 0, 128}, {142, 0, 113}, {159, 0, 96}},
             {{0, 128, 128}, {0, 113, 142}, {0, 96, 159}, {0, 73, 182}, {0, 43, 212},
              {0, 0, 255}, {42, 0, 213}, {73, 0, 182}, {96, 0, 159}, {113, 0, 142}},
             {{0, 182, 73}, {0, 159, 96}, {0, 142, 113}, {0, 128, 128}, {0, 113, 142},
              {0, 96, 159}, {0, 73, 182}, {0, 43, 212}, {0, 0, 255}, {42, 0, 213}},
             {{43, 212, 0}, {0, 255, 0}, {0, 213, 42}, {0, 182, 73}, {0, 159, 96},
              {0, 142, 113}, {0, 128, 128}, {0, 113, 142}, {0, 96, 159}, {0, 73, 182}},
             {{113, 142, 0}, {96, 159, 0}, {73, 182, 0}, {43, 212, 0}, {0, 255, 0},
              {0, 213, 42}, {0, 182, 73}, {0, 159, 96}, {0, 142, 113}, {0, 128, 128}},
             {{159, 96, 0}, {142, 113, 0}, {128, 128, 0}, {113, 142, 0}, {96, 159, 0},
              {73, 182, 0}, {43, 212, 0}, {0, 255, 0}, {0, 213, 42}, {0, 182, 73}},
             {{255, 0, 0}, {212, 42, 0}, {182, 73, 0}, {159, 96, 0}, {142, 113, 0},
              {128, 128, 0}, {113, 142, 0}, {96, 159, 0}, {73, 182, 0}, {43, 212, 0}},
        }},
    [STARTUP] = {
        TIMING(7, 2, 30, 1),
        .frames = {SWEEP(AMBER), SOLID(AMBER), SOLID(AMBER), SOLID(AMBER), SOLID(AMBER)}},
    [BLUETOOTH_PAIR] = {TIMING(1, 3, 40, 1), .frames = {BAR(AMBER)}},
    [BLUETOOTH_SEARCH] = {TIMING(1, 10, 40, 1), .frames = {BAR(AMBER)}},
    [SWITCH_PAIR] = {TIMING(1, 3, 20, 1), .frames = {BAR(BLUE)}},
    [SWITCH_SEARCH] = {TIMING(1, 10, 20, 1), .frames = {BAR(BLUE)}},
    [FLASHPLAY_PAIR] = {TIMING(1, 3, 20, 1), .frames = {BAR(GREEN)}},
    [FLASHPLAY_SEARCH] = {TIMING(1, 10, 20, 1), .frames = {BAR(GREEN)}},
    [CALIBRATION] = {TIMING(1, 4, 20, 1), .frames = {CENTER(RED, 4, 5)}},
    [BATTERY_WARNING] = {TIMING(2, 12, 15, 1), .frames = {SOLID(RED)}},
    [CHARGE_LOW] = {TIMING(1, 12, 30, 1), .frames = {SOLID(RED)}},
    [CHARGE_MEDIUM] = {TIMING(1, 12, 50, 1), .frames = {SOLID(RGB(255, 100, 0))}},
    [CHARGE_HIGH] = {TIMING(1, 12, 30, 1), .frames = {SOLID(BLUE)}},
    [CHARGED] = {
        TIMING(7, 2, 30, 1),
        .frames = {SWEEP(AMBER), SOLID(AMBER), SOLID(AMBER)}},
    [OTHER_SEARCH] = {TIMING(0, 1, 20, 5), .frames = {SOLID(RED)}},
    [WHITE_CHASE] = {
        TIMING(9, 1, 20, 1),
        .frames = {
            {WHITE, RED, RED, RED, RED, RED, RED, RED, RED, RED},
            {RED, WHITE, RED, RED, RED, RED, RED, RED, RED, RED},
            {RED, RED, WHITE, RED, RED, RED, RED, RED, RED, RED},
            {RED, RED, RED, WHITE, RED, RED, RED, RED, RED, RED},
            {RED, RED, RED, RED, WHITE, RED, RED, RED, RED, RED},
            {RED, RED, RED, RED, RED, WHITE, RED, RED, RED, RED},
            {RED, RED, RED, RED, RED, RED, WHITE, RED, RED, RED},
            {RED, RED, RED, RED, RED, RED, RED, WHITE, RED, RED},
            {RED, RED, RED, RED, RED, RED, RED, RED, WHITE, RED},
            {RED, RED, RED, RED, RED, RED, RED, RED, RED, WHITE},
        }},
    [COLOR_CYCLE] = {
        TIMING(9, 10, 20, 2),
        .frames = {
            [0] = SOLID(RGB(0, 0, 100)),
            [2] = SOLID(RGB(50, 0, 50)),
            [4] = SOLID(RGB(50, 50, 0)),
            [6] = SOLID(RGB(0, 100, 0)),
            [8] = SOLID(RGB(0, 50, 50)),
        }},
    [BANK_OFF] = {TIMING(0, 12, 30, 1)},
    [DRAGON_BALL_STARTUP] = {TIMING(6, 2, 30, 1), .frames = {DRAGON_FRAMES}},
    [DRAGON_BALL_CHARGED] = {TIMING(8, 2, 30, 1), .frames = {DRAGON_FRAMES}},
    [ELYSIA_STARTUP] = {
        TIMING(7, 2, 30, 1),
        .frames = {SWEEP(CORAL), SOLID(CORAL), SOLID(CORAL), SOLID(CORAL), SOLID(CORAL)}},
    [ELYSIA_CHARGED] = {
        TIMING(8, 2, 30, 1),
        .frames = {SWEEP(CORAL), SOLID(CORAL), SOLID(CORAL), SOLID(CORAL)}},
};
// clang-format on

const Pattern *patterns_bank(unsigned bank)
{
    return bank < BANK_COUNT ? &patterns[bank] : &patterns[PROFILE];
}

uint8_t patterns_byte(unsigned offset)
{
    return ((const uint8_t *)patterns)[offset];
}

void patterns_upload(const uint8_t *data, uint16_t size)
{
    Pattern *profile = &patterns[PROFILE];
    if (size != sizeof *profile || !memcmp(profile, data, size))
        return;
    memcpy(profile, data, size);
    if (animation_bank() == PROFILE)
        animation_loop(PROFILE);
}
