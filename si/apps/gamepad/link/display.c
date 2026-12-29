#include "apps/gamepad/link/display.h"
#include "apps/gamepad/lighting/animation.h"
#include "apps/gamepad/lighting/render.h"
#include "apps/gamepad/link/board_state.h"
#include "apps/gamepad/link/command.h"
#include "apps/gamepad/link/identity.h"
#include <stdbool.h>
#include <string.h>

/* The low nibble of Main's transport icon is independent of SELECT. */
enum { ICON_BLUETOOTH = 1, ICON_SWITCH = 3, ICON_FLASHPLAY = 4 };
enum { ICON_MASK = 15 };
/* DisplayState.link */
enum { SEARCHING, CONNECTED, UNPAIRED, LAST_LINK };
/* DisplayState.battery: the level, and what the charger does. */
enum { BATTERY_LEVEL_MASK = 15, BATTERY_POWER_SHIFT = 4 };
enum { LEVEL_MEDIUM = 2, LEVEL_HIGH = 4 };
enum { POWER_NONE, POWER_CHARGING, POWER_CHARGED };

enum { DRAGON_BALL_Z_MODEL = 144, ELYSIA_MODEL = 145 };

static AnimationBank startup_bank(uint8_t model)
{
    switch (model) {
        case DRAGON_BALL_Z_MODEL:
            return DRAGON_BALL_STARTUP;
        case ELYSIA_MODEL:
            return ELYSIA_STARTUP;
        default:
            return STARTUP;
    }
}

static AnimationBank charged_bank(uint8_t model)
{
    switch (model) {
        case DRAGON_BALL_Z_MODEL:
            return DRAGON_BALL_CHARGED;
        case ELYSIA_MODEL:
            return ELYSIA_CHARGED;
        default:
            return CHARGED;
    }
}

static AnimationBank charging_bank(uint8_t level)
{
    if (level < LEVEL_MEDIUM)
        return CHARGE_LOW;
    return level < LEVEL_HIGH ? CHARGE_MEDIUM : CHARGE_HIGH;
}

static AnimationBank search_bank(const DisplayState *state)
{
    bool pair = state->link == UNPAIRED;
    switch (state->transport & ICON_MASK) {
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

void display_loop(AnimationBank bank)
{
    if (animation_bank_valid(bank))
        animation_select(bank, ANIMATION_LOOP);
}

static void apply(const DisplayState *state)
{
    uint8_t bank = PROFILE;
    switch (state->mode) {
        case DISPLAY_OFF:
            display_loop(BANK_OFF);
            return;
        case DISPLAY_TRANSITION:
            animation_select(startup_bank(identity_model()), ANIMATION_ONCE);
            return;
        case DISPLAY_PROFILE:
            bank = animation_bank();
            break;
        case DISPLAY_DOCK:
            return;
        case DISPLAY_CALIBRATION:
            display_loop(CALIBRATION);
            return;
        case DISPLAY_IDLE:
        default:
            break;
    }

    if (board.display_enabled) {
        switch (state->link) {
            case CONNECTED:
                if ((state->battery & BATTERY_LEVEL_MASK) < LEVEL_MEDIUM)
                    bank = BATTERY_WARNING;
                else
                    bank = PROFILE;
                /* External power overrides the low battery indication. */
                if ((state->battery >> BATTERY_POWER_SHIFT) != POWER_NONE)
                    bank = PROFILE;
                break;
            case SEARCHING:
            case LAST_LINK:
            case UNPAIRED:
                bank = search_bank(state);
                break;
            default:
                return;
        }
    } else {
        uint8_t power = state->battery >> BATTERY_POWER_SHIFT;
        uint8_t level = state->battery & BATTERY_LEVEL_MASK;
        if (power == POWER_CHARGED) {
            animation_select(charged_bank(identity_model()), ANIMATION_ONCE);
            return;
        }
        if (power == POWER_CHARGING)
            bank = charging_bank(level);
    }
    animation_loop(bank);
}

/* While docked, command 33 owns the strip. */
bool leds_borrowed(void)
{
    return board.display.mode == DISPLAY_DOCK;
}

void display_receive(const DisplayState *state)
{
    if (state->enabled > 1)
        return;
    if (!memcmp(state, &board.display, sizeof *state)) {
        command_ack(DISPLAY, 1);
        return;
    }
    memcpy(&board.display, state, sizeof *state);
    if (state->enabled == 1)
        board.display_enabled = 1;
    else if (state->enabled == 0)
        board.display_enabled = 0;
    apply(state);
    command_ack(DISPLAY, 1);
}
