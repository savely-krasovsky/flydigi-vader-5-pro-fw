#include "profile/report.h"
#include "base/wire.h"
#include "input/sample.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"
#include <string.h>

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

static void feedback(void)
{
    const FeedbackProfile *profile = &controller.feedback;
    if (!profile->enabled || profile->enabled == UNBOUND)
        return;
    const volatile Controller *input = &controller;
    /* Keep the previous sample available throughout the three bindings. */
    register uint32_t previous __asm__("r11") = input->feedback_buttons;
    __asm__("" : : "r"(previous));
    uint32_t buttons = input->flashplay_input.buttons;
    for (unsigned i = 0; i < FEEDBACK_BINDINGS; i++) {
        const FeedbackBinding *binding = &profile->bindings[i];
        if (binding->source == UNBOUND)
            continue;
        /* The press path tests a bit index. The held path shifts a
         * word and produces a zero mask for indices past bit 31. */
        switch (binding->mode) {
            case FEEDBACK_PRESS: {
                uint32_t mask = 1u << (binding->source & 31);
                if ((buttons & mask) && !(previous & mask))
                    start_feedback(binding);
                else if (feedback_ticks) {
                    register unsigned ticks __asm__("r2") = feedback_ticks - 1;
                    __asm__("" : : "r"(ticks));
                    feedback_ticks = ticks;
                } else
                    clear_feedback();
                break;
            }
            case FEEDBACK_HELD: {
                /* The PI32v2 register shift returns zero above 31. */
                uint32_t mask;
                __asm__("%0 = %1 << %2" : "=r"(mask) : "r"(1u), "r"((unsigned)binding->source));
                if (buttons & mask)
                    start_feedback(binding);
                else if (previous & mask)
                    clear_feedback();
                break;
            }
        }
    }
    startup.board.left = feedback_left;
    startup.board.right = feedback_right;
    controller.feedback_buttons = buttons;
}

void flashplay_frame(FlashplayInput *input)
{
    if (!controller.peer_state)
        return;
    const MainSample *sample = &controller.sample;
    /* Main can refresh the shared sample between the axis and trigger
     * transfers. Clear the bytes after the button word before polling,
     * then publish only after the sensor readings have joined it. */
    __builtin_memset((uint8_t *)input + sizeof input->buttons, 0,
                     sizeof *input - sizeof input->buttons);
    input->buttons = sample_buttons();
    memcpy(input->axes, sample->axes, sizeof input->axes);
    memcpy(input->triggers, sample->triggers, sizeof input->triggers);
    input->gyro_x = sample_gyro_x();
    input->gyro_y = sample_gyro_y();
    input->battery = sample_battery();
    memcpy(&controller.flashplay_input, input, sizeof *input);
    if (controller.peer_state != 1)
        return;
    if (controller.flashplay_length) {
        controller.flashplay_length = 0;
        return;
    }
    feedback();
    if (controller.mapping_mode) {
        flashplay_send_direct();
        return;
    }
    mapping_controls();
    mapping_motion();
    mapping_tick();
    TouchReport report;
    flashplay_output(&report);
}
