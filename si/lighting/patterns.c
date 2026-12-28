#include "lighting/patterns.h"
#include "lighting/animation.h"
#include "lighting/pattern_state.h"
#include "lighting/player.h"
#include <string.h>

#define RGB(r, g, b) {r, g, b}
#define RED          {255, 0, 0}
#define WHITE        {255, 255, 255}
#define AMBER        {255, 80, 5}
#define BLUE         {28, 90, 250}
#define GREEN        {0, 170, 100}
#define ORANGE       {255, 30, 0}
#define HIGHLIGHT    {255, 74, 0}
#define CORAL        {255, 54, 60}

#define TIMING(end, delay, level, style)                                                           \
    .format = PATTERN_FORMAT, .last = end, .interval = delay, .brightness = level,                 \
    .led_count = LED_COUNT, .gradient = style,                                                     \
    .mask = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255}

#define BAR(c)   {[2] = c, c, c, c, c, c}
#define SOLID(c) {c, c, c, c, c, c, c, c, c, c}
#define SWEEP(c)                                                                                   \
    {[4] = c, c}, {[3] = c, c, c, c}, {[2] = c, c, c, c, c, c},                                    \
    {                                                                                              \
        [1] = c, c, c, c, c, c, c, c                                                               \
    }

/* The orange sweep has a brighter pixel, first on the left and then
 * on the right. The charged version holds two extra dark frames. */
#define DRAGON_FRAMES                                                                              \
    {[4] = ORANGE, ORANGE}, {[3] = ORANGE, ORANGE, ORANGE, ORANGE},                                \
        {[2] = HIGHLIGHT, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE},                                 \
        {[1] = ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, HIGHLIGHT, ORANGE},                 \
        {ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, HIGHLIGHT, ORANGE, ORANGE},       \
        {ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, HIGHLIGHT, ORANGE, ORANGE},       \
    {                                                                                              \
        ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, ORANGE, HIGHLIGHT, ORANGE, ORANGE          \
    }

Pattern
    patterns[BANK_COUNT] =
        {
            /* The same moving gradient that Main decodes from its default LGHT record. */
            [PROFILE] = {TIMING(9, 4, 20, 1), .frames =
                                                  {
                                                      {{159, 0, 96},
                                                       {182, 0, 73},
                                                       {212, 0, 43},
                                                       {255, 0, 0},
                                                       {212, 42, 0},
                                                       {182, 73, 0},
                                                       {159, 96, 0},
                                                       {142, 113, 0},
                                                       {128, 128, 0},
                                                       {113, 142, 0}},
                                                      {{113, 0, 142},
                                                       {128, 0, 128},
                                                       {142, 0, 113},
                                                       {159, 0, 96},
                                                       {182, 0, 73},
                                                       {212, 0, 43},
                                                       {255, 0, 0},
                                                       {212, 42, 0},
                                                       {182, 73, 0},
                                                       {159, 96, 0}},
                                                      {{42, 0, 213},
                                                       {73, 0, 182},
                                                       {96, 0, 159},
                                                       {113, 0, 142},
                                                       {128, 0, 128},
                                                       {142, 0, 113},
                                                       {159, 0, 96},
                                                       {182, 0, 73},
                                                       {212, 0, 43},
                                                       {255, 0, 0}},
                                                      {{0, 73, 182},
                                                       {0, 43, 212},
                                                       {0, 0, 255},
                                                       {42, 0, 213},
                                                       {73, 0, 182},
                                                       {96, 0, 159},
                                                       {113, 0, 142},
                                                       {128, 0, 128},
                                                       {142, 0, 113},
                                                       {159, 0, 96}},
                                                      {{0, 128, 128},
                                                       {0, 113, 142},
                                                       {0, 96, 159},
                                                       {0, 73, 182},
                                                       {0, 43, 212},
                                                       {0, 0, 255},
                                                       {42, 0, 213},
                                                       {73, 0, 182},
                                                       {96, 0, 159},
                                                       {113, 0, 142}},
                                                      {{0, 182, 73},
                                                       {0, 159, 96},
                                                       {0, 142, 113},
                                                       {0, 128, 128},
                                                       {0, 113, 142},
                                                       {0, 96, 159},
                                                       {0, 73, 182},
                                                       {0, 43, 212},
                                                       {0, 0, 255},
                                                       {42, 0, 213}},
                                                      {{43, 212, 0},
                                                       {0, 255, 0},
                                                       {0, 213, 42},
                                                       {0, 182, 73},
                                                       {0, 159, 96},
                                                       {0, 142, 113},
                                                       {0, 128, 128},
                                                       {0, 113, 142},
                                                       {0, 96, 159},
                                                       {0, 73, 182}},
                                                      {{113, 142, 0},
                                                       {96, 159, 0},
                                                       {73, 182, 0},
                                                       {43, 212, 0},
                                                       {0, 255, 0},
                                                       {0, 213, 42},
                                                       {0, 182, 73},
                                                       {0, 159, 96},
                                                       {0, 142, 113},
                                                       {0, 128, 128}},
                                                      {{159, 96, 0},
                                                       {142, 113, 0},
                                                       {128, 128, 0},
                                                       {113, 142, 0},
                                                       {96, 159, 0},
                                                       {73, 182, 0},
                                                       {43, 212, 0},
                                                       {0, 255, 0},
                                                       {0, 213, 42},
                                                       {0, 182, 73}},
                                                      {{255, 0, 0},
                                                       {212, 42, 0},
                                                       {182, 73, 0},
                                                       {159, 96, 0},
                                                       {142, 113, 0},
                                                       {128, 128, 0},
                                                       {113, 142, 0},
                                                       {96, 159, 0},
                                                       {73, 182, 0},
                                                       {43, 212, 0}},
                                                  }},
            [STARTUP] = {TIMING(7, 2, 30, 1), .frames = {SWEEP(AMBER), SOLID(AMBER), SOLID(AMBER),
                                                         SOLID(AMBER), SOLID(AMBER)}},
            [BLUETOOTH_PAIR] = {TIMING(1, 3, 40, 1), .frames = {BAR(AMBER)}},
            [BLUETOOTH_SEARCH] = {TIMING(1, 10, 40, 1), .frames = {BAR(AMBER)}},
            [SWITCH_PAIR] = {TIMING(1, 3, 20, 1), .frames = {BAR(BLUE)}},
            [SWITCH_SEARCH] = {TIMING(1, 10, 20, 1), .frames = {BAR(BLUE)}},
            [FLASHPLAY_PAIR] = {TIMING(1, 3, 20, 1), .frames = {BAR(GREEN)}},
            [FLASHPLAY_SEARCH] = {TIMING(1, 10, 20, 1), .frames = {BAR(GREEN)}},
            [CALIBRATION] = {TIMING(1, 4, 20, 1), .frames = {{[4] = RED, RED}}},
            [BATTERY_WARNING] = {TIMING(2, 12, 15, 1), .frames = {SOLID(RED)}},
            [CHARGE_LOW] = {TIMING(1, 12, 30, 1), .frames = {SOLID(RED)}},
            [CHARGE_MEDIUM] = {TIMING(1, 12, 50, 1), .frames = {SOLID(RGB(255, 100, 0))}},
            [CHARGE_HIGH] = {TIMING(1, 12, 30, 1), .frames = {SOLID(BLUE)}},
            [CHARGED] = {TIMING(7, 2, 30, 1), .frames = {SWEEP(AMBER), SOLID(AMBER), SOLID(AMBER)}},
            [OTHER_SEARCH] = {TIMING(0, 1, 20, 5), .frames = {SOLID(RED)}},
            [WHITE_CHASE] = {TIMING(9, 1, 20, 1),
                             .frames =
                                 {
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
            [COLOR_CYCLE] = {TIMING(9, 10, 20, 2), .frames =
                                                       {
                                                           [0] = SOLID(RGB(0, 0, 100)),
                                                           [2] = SOLID(RGB(50, 0, 50)),
                                                           [4] = SOLID(RGB(50, 50, 0)),
                                                           [6] = SOLID(RGB(0, 100, 0)),
                                                           [8] = SOLID(RGB(0, 50, 50)),
                                                       }},
            [BANK_OFF] = {TIMING(0, 12, 30, 1)},
            [DRAGON_BALL_STARTUP] = {TIMING(6, 2, 30, 1), .frames = {DRAGON_FRAMES}},
            [DRAGON_BALL_CHARGED] = {TIMING(8, 2, 30, 1), .frames = {DRAGON_FRAMES}},
            [ELYSIA_STARTUP] = {TIMING(7, 2, 30, 1),
                                .frames = {SWEEP(CORAL), SOLID(CORAL), SOLID(CORAL), SOLID(CORAL),
                                           SOLID(CORAL)}},
            [ELYSIA_CHARGED] = {TIMING(8, 2, 30, 1),
                                .frames = {SWEEP(CORAL), SOLID(CORAL), SOLID(CORAL), SOLID(CORAL)}},
};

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
    if (player.bank == PROFILE)
        animation_loop(PROFILE);
}
