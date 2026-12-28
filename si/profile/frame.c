#include "profile/frame.h"
#include "base/wire.h"
#include "input/sample.h"
#include "link/board.h"
#include "link/exchange.h"
#include "profile/controls.h"
#include "profile/flashplay_state.h"
#include "profile/motion.h"
#include "profile/report.h"
#include "profile/tick.h"
#include "system/connection.h"
#include <string.h>

FlashplayState flashplay_state;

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

static void feedback(void)
{
    const FeedbackProfile *profile = &flashplay_state.feedback;
    if (!profile->enabled || profile->enabled == UNBOUND)
        return;
    uint32_t previous = flashplay_state.feedback_buttons;
    uint32_t buttons = flashplay_state.input.buttons;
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
    flashplay_state.feedback_buttons = buttons;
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
    feedback();
    if (flashplay_state.mapping_mode) {
        flashplay_send_direct();
        return;
    }
    mapping_controls();
    mapping_motion();
    mapping_tick();
    TouchReport report;
    flashplay_output(&report);
}

void flashplay_reset(void)
{
    flashplay_state.mapping_mode = 0;
    memset(&flashplay_state.feedback, UNBOUND, sizeof flashplay_state.feedback);
}
