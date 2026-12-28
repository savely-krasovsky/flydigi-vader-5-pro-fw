#include "link/board.h"
#include "lighting/led.h"
#include "lighting/patterns.h"
#include "system/flags.h"

/* The reassembly limits exceed the lengths accepted by the final handlers.
 * An in-order chunk can therefore get an acknowledgement even when the
 * handler ignores the resulting record. */
static uint8_t pattern_buffer[400];
static uint8_t color_buffer[100];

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
void board_update_pairing(void)
{
    enum { PAIR_SEARCHING = 0, PAIR_LINKED = 1 };
    /* Preserve a pending reset code while the link is down. */
    if (link_flags_test(PEER_LINKED))
        board.pairing = PAIR_LINKED;
    else if (board.pairing == PAIR_LINKED)
        board.pairing = PAIR_SEARCHING;
}
