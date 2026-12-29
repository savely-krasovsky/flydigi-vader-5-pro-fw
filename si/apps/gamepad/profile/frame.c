#include "apps/gamepad/profile/frame.h"
#include "include_lib/btstack/flashplay.h"
#include "apps/gamepad/profile/command.h"
#include "apps/gamepad/link/wire.h"
#include "apps/gamepad/input/sample.h"
#include "apps/gamepad/link/board.h"
#include "apps/gamepad/link/exchange.h"
#include "apps/gamepad/profile/controls.h"
#include "apps/gamepad/profile/report.h"
#include "apps/gamepad/profile/motion.h"
#include "apps/gamepad/profile/tick.h"
#include "system/connection.h"
#include <string.h>

/* The state of Flashplay. Only the calls from outside, at the end of this
 * file, name it; everything else gets it from them. */
static FlashplayState flashplay_state;

static Mapper mapper;

static Mapping mapping = {
    .signature = MAPPING_SIGNATURE,
    .version = MAPPING_CURRENT,
    .header = {0x56, 0x78},
    .axes = {{10, 40, 190, 34, 62, 0, 0, 0, 0},
             {UNBOUND, 142, 87, 30, 22, 0, 0, 0, 0},
             {UNBOUND, 40, 238, 30, 22, 0, 0, 0, 0}},
    .motion = {[0 ... MOTION_BINDINGS - 1] = {.source = UNBOUND, .type = UNBOUND}},
    .buttons = {{4, MAP_DIRECT, .first = 173, .second = 87},
                {5, MAP_DIRECT, .first = 113, .second = 228},
                {3, MAP_DIRECT, .first = 241, .second = 228},
                {1, MAP_DIRECT, .first = 177, .second = 143},
                {2, MAP_DIRECT, .first = 175, .second = 115},
                {0, MAP_DIRECT, .first = 215, .second = 234},
                [6 ... BUTTON_BINDINGS - 1] = {.source = UNBOUND, .type = UNBOUND}},
    .steps = {[0 ... STEP_COUNT - 1] = {.type = UNBOUND, .x = UNBOUND}}};

uint8_t feedback_ticks, feedback_left, feedback_right;

static inline void clear_feedback(void)
{
    feedback_ticks = 0;
    feedback_left = 0;
    feedback_right = 0;
}

static inline void start_feedback(const volatile FeedbackBinding *binding)
{
    enum { LEFT_ONLY = 1, RIGHT_ONLY = 2 };
    /* A profile update can arrive while the feedback timer is armed.
     * Keep the selected motor and use one level for both outputs. */
    uint8_t duration = binding->duration;
    uint8_t motor = binding->motor;
    feedback_ticks = duration;
    switch (motor) {
        case LEFT_ONLY:
            feedback_left = binding->level;
            feedback_right = 0;
            break;
        case RIGHT_ONLY: {
            /* The level is read before the other motor stops. */
            uint8_t level = binding->level;
            feedback_left = 0;
            feedback_right = level;
            break;
        }
        default:
            feedback_left = binding->level;
            feedback_right = feedback_left;
            break;
    }
}

static void press_feedback(const FeedbackBinding *binding, uint32_t buttons, uint32_t previous)
{
    uint32_t mask = 1u << (binding->source % BUTTON_SOURCES);
    if ((buttons & mask) && !(previous & mask))
        start_feedback(binding);
    else if (feedback_ticks)
        feedback_ticks--;
    else
        clear_feedback();
}

static void held_feedback(const FeedbackBinding *binding, uint32_t buttons, uint32_t previous)
{
    uint32_t mask = binding->source < BUTTON_SOURCES ? 1u << binding->source : 0;
    if (buttons & mask)
        start_feedback(binding);
    else if (previous & mask)
        clear_feedback();
}

static void feedback(FlashplayState *flashplay)
{
    const FeedbackProfile *profile = &flashplay->feedback;
    if (!profile->enabled || profile->enabled == UNBOUND)
        return;
    uint32_t previous = flashplay->feedback_buttons;
    uint32_t buttons = flashplay->input.buttons;
    for (unsigned i = 0; i < FEEDBACK_BINDINGS; i++) {
        const FeedbackBinding *binding = &profile->bindings[i];
        if (binding->source == UNBOUND)
            continue;
        switch (binding->mode) {
            case FEEDBACK_PRESS:
                press_feedback(binding, buttons, previous);
                break;
            case FEEDBACK_HELD:
                held_feedback(binding, buttons, previous);
                break;
            default:
                break;
        }
    }
    board_set_motors(feedback_left, feedback_right);
    flashplay->feedback_buttons = buttons;
}

void flashplay_frame(FlashplayInput *input)
{
    if (!connection_state()->peer)
        return;
    const MainSample *sample = (const MainSample *)main_sample();
    /* Main can refresh the shared sample between the axis and trigger
     * transfers. Clear the bytes after the button word before polling,
     * then publish only after the sensor readings have joined it. */
    __builtin_memset((uint8_t *)input + sizeof input->buttons, 0,
                     sizeof *input - sizeof input->buttons);
    input->buttons = sample_buttons();
    memcpy(input->axes, sample->axes, sizeof input->axes);
    memcpy(input->triggers, sample->triggers, sizeof input->triggers);
    input->gyro_x = (int16_t)sample_gyro_x();
    input->gyro_y = (int16_t)sample_gyro_y();
    input->battery = sample_battery();
    memcpy(&flashplay_state.input, input, sizeof *input);
    if (connection_state()->peer != 1)
        return;
    if (flashplay_state.length) {
        flashplay_state.length = 0;
        return;
    }
    feedback(&flashplay_state);
    if (flashplay_state.mapping_mode) {
        flashplay_send_direct(&mapper, &flashplay_state);
        return;
    }
    mapping_controls(&mapper, &mapping, &flashplay_state);
    mapping_motion(&mapper, &mapping, &flashplay_state);
    mapping_tick(&mapper, &mapping);
    TouchReport report;
    flashplay_output(&mapper, &mapping, &flashplay_state, &report);
}

void flashplay_reset(void)
{
    flashplay_state.mapping_mode = 0;
    memset(&flashplay_state.feedback, UNBOUND, sizeof flashplay_state.feedback);
}

void flashplay_command(const uint8_t *value, unsigned length, uint8_t serial[FLASHPLAY_SERIAL_SIZE])
{
    flashplay_receive(&mapper, &mapping, &flashplay_state, value, length, serial);
}

void mapping_start(int (*random_bytes)(uint8_t *output, uint8_t length))
{
    mapping_reset(&mapper, &mapping, random_bytes);
}
