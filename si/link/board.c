#include "link/board.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"
#include "lighting/patterns.h"
#include "lighting/led.h"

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

#pragma code_seg(".text.buttons_trigger")
void board_update_pairing(void)
{
    enum { PAIR_SEARCHING = 0, PAIR_LINKED = 1 };
    const volatile Controller *pad = &controller;
    /* Preserve a pending reset code while the link is down. */
    if (pad->flags & PEER_LINKED)
        startup.board.pairing = PAIR_LINKED;
    else if (startup.board.pairing == PAIR_LINKED)
        startup.board.pairing = PAIR_SEARCHING;
}

#pragma code_seg()
