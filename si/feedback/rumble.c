#include "feedback/rumble.h"
#include "driver/motors.h"
#include "reconstruction/ram.h"
#include <stddef.h>

/* A new request can replace the cache between publication and output.
 * Keep the computed level for this channel and sample only its partner. */
static inline void output(Motor motor, uint8_t level)
{
    if (motor == MOTOR_LEFT)
        motor_output(level, controller.motors[MOTOR_RIGHT]);
    else
        motor_output(controller.motors[MOTOR_LEFT], level);
}

static inline void advance(Motor motor)
{
    volatile Rumble *rumble = &controller.rumble;
    uint8_t kick = rumble->kick[motor];
    uint8_t request;
    if (kick) {
        /* A concurrent request sees the quiet count clear on opposite
         * sides of the kick update for the two motors. */
        if (motor == MOTOR_LEFT)
            rumble->quiet[motor] = 0;
        /* Both the byte store and the expiry test use the new value. */
        uint8_t remaining = kick - 1;
        __asm__("" : "+r"(remaining));
        rumble->kick[motor] = remaining;
        if (motor == MOTOR_RIGHT)
            rumble->quiet[motor] = 0;
        if (remaining)
            return;
    } else if ((request = rumble->request[motor]) != 0) {
        rumble->quiet[motor] = 0;
    } else {
        uint8_t quiet = rumble->quiet[motor];
        if (quiet < 3)
            rumble->quiet[motor] = quiet + 1;
        else {
            controller.motors[motor] = 0;
            output(motor, 0);
            controller.motor[motor].active = 0;
        }
        return;
    }
    uint8_t minimum = rumble->range[motor].minimum;
    uint8_t maximum = rumble->range[motor].maximum;
    /* At kick expiry the range is sampled before the pending request. */
    if (kick)
        request = rumble->request[motor];
    uint8_t level = minimum + request * (maximum - minimum) / 255;
    controller.motors[motor] = level;
    output(motor, level);
}

void rumble_tick(void)
{
    Rumble *rumble = &controller.rumble;
    /* The flag test consumes the offset register before reloading it
     * for the clear. Folding the XOR or reusing the original offset
     * moves the EP2 sampling point. */
    if (!rumble->timeout[MOTOR_LEFT]) {
        unsigned offset = offsetof(Controller, rumble_override.active);
        __asm__("" : "+r"(offset));
        uint8_t active = controller_memory.bytes[offset];
        register unsigned inverted __asm__("r0") = active ^ 1u;
        __asm__("" : "+r"(inverted));
        if (!(inverted & 1))
            controller.rumble_override.active = 0;
    }
    advance(MOTOR_LEFT);
    advance(MOTOR_RIGHT);
    for (unsigned i = 0; i < MOTOR_COUNT; i++) {
        if (rumble->timeout[i] && !--rumble->timeout[i]) {
            controller.motors[i] = 0;
            rumble->request[i] = 0;
            rumble->quiet[i] = 0;
            output(i, 0);
        }
    }
}
