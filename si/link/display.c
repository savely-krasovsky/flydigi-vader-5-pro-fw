#include "link/display.h"
#include "lighting/animation.h"
#include "link/frame.h"
#include "link/identity.h"
#include "reconstruction/ram.h"
#include <stdbool.h>
#include <string.h>

/* The low nibble of Main's transport icon is independent of SELECT. */
enum { ICON_BLUETOOTH = 1, ICON_SWITCH = 3, ICON_FLASHPLAY = 4 };
enum { SEARCHING, CONNECTED, UNPAIRED, LAST_LINK };
enum {
    DISPLAY_OFF,
    DISPLAY_TRANSITION,
    DISPLAY_PROFILE,
    DISPLAY_IDLE,
    DISPLAY_DOCK,
    DISPLAY_CALIBRATION
};
enum { DRAGON_BALL_Z_MODEL = 144, ELYSIA_MODEL = 145 };

static void play_once(bool charged)
{
    AnimationBank bank;
    switch (identity_model()) {
        case DRAGON_BALL_Z_MODEL:
            bank = charged ? DRAGON_BALL_CHARGED : DRAGON_BALL_STARTUP;
            break;
        case ELYSIA_MODEL:
            bank = charged ? ELYSIA_CHARGED : ELYSIA_STARTUP;
            break;
        default:
            bank = charged ? CHARGED : STARTUP;
            break;
    }
    animation_select(bank, ANIMATION_ONCE);
}

static AnimationBank search_bank(const DisplayState *state)
{
    bool pair = state->link == UNPAIRED;
    switch (state->transport & 15) {
        case ICON_BLUETOOTH:
            return pair ? BLUETOOTH_PAIR : BLUETOOTH_SEARCH;
        case ICON_SWITCH:
            return pair ? SWITCH_PAIR : SWITCH_SEARCH;
        case ICON_FLASHPLAY:
            return pair ? FLASHPLAY_PAIR : FLASHPLAY_SEARCH;
        default:
            return OTHER_SEARCH;
    }
}

static void apply(const DisplayState *state)
{
    AnimationBank bank = PROFILE;
    switch (state->mode) {
        case DISPLAY_OFF:
            animation_select(BANK_OFF, ANIMATION_LOOP);
            return;
        case DISPLAY_TRANSITION:
            play_once(false);
            return;
        case DISPLAY_PROFILE:
            bank = controller.bank;
            break;
        case DISPLAY_DOCK:
            return;
        case DISPLAY_CALIBRATION:
            animation_select(CALIBRATION, ANIMATION_LOOP);
            return;
    }

    uint8_t power = state->battery >> 4;
    uint8_t level = state->battery & 15;
    if (board.display_enabled) {
        switch (state->link) {
            case SEARCHING:
            case UNPAIRED:
            case LAST_LINK:
                bank = search_bank(state);
                break;
            case CONNECTED:
                bank = !power && level < 2 ? BATTERY_WARNING : PROFILE;
                break;
            default:
                return;
        }
    } else if (power == 2) {
        play_once(true);
        return;
    } else if (power == 1)
        bank = level < 2 ? CHARGE_LOW : level < 4 ? CHARGE_MEDIUM : CHARGE_HIGH;

    animation_loop(bank);
}

void display_receive(const DisplayState *state)
{
    if (state->enabled > 1)
        return;
    if (memcmp(state, &board.display, sizeof *state)) {
        memcpy(&board.display, state, sizeof *state);
        board.display_enabled = state->enabled;
        apply(state);
    }
    frame_ack(DISPLAY, 1);
}
