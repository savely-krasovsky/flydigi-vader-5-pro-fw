#include "apps/gamepad/link/board.h"
#include "include_lib/btstack/product.h"
#include "kernel/interrupt.h"
#include "apps/gamepad/lighting/led.h"
#include "apps/gamepad/lighting/patterns.h"
#include "apps/gamepad/link/board_state.h"
#include "system/flags.h"

enum { PATTERN_CAPACITY = 400, COLOR_CAPACITY = 100 };

/* The reassembly limits exceed the lengths accepted by the final handlers.
 * An in-order chunk can therefore get an acknowledgement even when the
 * handler ignores the resulting record. */
static uint8_t pattern_buffer[PATTERN_CAPACITY];
static uint8_t color_buffer[COLOR_CAPACITY];

Board board = {
    .animation = {.buffer = pattern_buffer,
                  .capacity = sizeof pattern_buffer,
                  .complete = patterns_upload},
    .colors = {.buffer = color_buffer, .capacity = sizeof color_buffer, .complete = led_upload},
    .pairing = PAIRING_INITIAL,
    .display_enabled = 1,
    /* Out-of-range sentinels make the first valid display request a change. */
    .display = {.link = 4, .enabled = 2, .mode = 6},
};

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
    interrupt_lock();
    board.left = left;
    board.right = right;
    interrupt_unlock();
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
