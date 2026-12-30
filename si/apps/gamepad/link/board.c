#include "link/board.h"
#include "base/state.h"
#include "kernel/interrupt.h"
#include "lighting/led.h"
#include "lighting/patterns.h"
#include "state/flags.h"

enum { PATTERN_CAPACITY = 400, COLOR_CAPACITY = 100 };

/* The reassembly limits exceed the lengths accepted by the final handlers.
 * An in-order chunk can therefore get an acknowledgement even when the
 * handler ignores the resulting record. */
static uint8_t pattern_buffer[PATTERN_CAPACITY];
static uint8_t color_buffer[COLOR_CAPACITY];

/* What SI keeps for Main: the two uploads, what its display shows, and what
 * the exchange reports of the pairing and the motors. */
typedef struct {
    Upload animation, colors;
    uint8_t pairing;
    uint32_t display_enabled;
    DisplayState display;
    uint8_t left, right;
} Board;

_Static_assert(sizeof(Board) == 48 && offsetof(Board, colors) == 16, "upload ports");
_Static_assert(offsetof(Board, pairing) == 32 && offsetof(Board, display_enabled) == 36, "link");
_Static_assert(offsetof(Board, display) == 40 && offsetof(Board, left) == 45 &&
                   offsetof(Board, right) == 46,
               "feedback");

MODULE_STATE Board board = {
    .animation = {.buffer = pattern_buffer,
                  .capacity = sizeof pattern_buffer,
                  .complete = patterns_upload},
    .colors = {.buffer = color_buffer, .capacity = sizeof color_buffer, .complete = led_upload},
    .pairing = PAIRING_INITIAL,
    .display_enabled = 1,
    /* Out-of-range sentinels make the first valid display request a change. */
    .display = {.link = 4, .enabled = 2, .mode = 6},
};

void board_start(void)
{
    board.pairing = PAIRING_INITIAL;
    board.left = 0;
    board.right = 0;
}

Upload *board_animation(void)
{
    return &board.animation;
}

Upload *board_colors(void)
{
    return &board.colors;
}

DisplayState *board_display(void)
{
    return &board.display;
}

bool board_display_enabled(void)
{
    return board.display_enabled;
}

uint8_t board_pairing(void)
{
    return board.pairing;
}

void board_set_pairing(uint8_t pairing)
{
    board.pairing = pairing;
}

void board_set_display(bool enabled)
{
    board.display_enabled = enabled;
}

void board_set_motors(uint8_t left, uint8_t right)
{
    local_irq_disable();
    board.left = left;
    board.right = right;
    local_irq_enable();
}

void board_latch_motors(uint8_t left, uint8_t right)
{
    board.left = left;
    board.right = right;
}

BoardMotors board_motors(void)
{
    const volatile Board *shared = &board;
    BoardMotors levels;
    levels.right = shared->right;
    levels.left = shared->left;
    return levels;
}

void board_update_pairing(void)
{
    enum { PAIR_SEARCHING = 0, PAIR_LINKED = 1 };
    /* Preserve a pending reset code while the link is down. */
    if (link_flags_test(PEER_LINKED))
        board.pairing = PAIR_LINKED;
    else if (board.pairing == PAIR_LINKED)
        board.pairing = PAIR_SEARCHING;
}
