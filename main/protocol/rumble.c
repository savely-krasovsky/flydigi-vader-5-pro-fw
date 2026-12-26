#include "protocol/rumble.h"
#include "base/clock.h"
#include "base/ram_code.h"
#include "base/trace.h"
#include "base/wire.h"
#include "haptics/commands.h"
#include "protocol/command.h"
#include "protocol/handlers.h"
#include "system/status.h"
#include <stdbool.h>
#include <stddef.h>

enum {
    HOLD_TICKS = 100, /* how long a rumble level lasts without a new request */
    /* How long the levels of CMD_VIBRATION last once it has given the
     * triggers theirs. The factory image 7.1.5.4 held them for 2 s, and SDL
     * repeats a level that goes on every 2 s, so a repeat that comes a little
     * late does not find the motors stopped. */
    DIRECT_HOLD_MS = 2250,
    STARTUP_DELAY_MS = 1500, /* no rumble this soon after power-on */
    TRACED_RUMBLE = 64,      /* every 64th rumble request is traced */
    TRACED_TIMED = 250       /* every 250th timed request is traced */
};

/* The payload of CMD_VIBRATION. */
typedef struct {
    uint8_t left, right; /* the grips */
    uint8_t lt, rt;      /* the trigger motors */
} VibrationRequest;

/* The whole CMD_XINPUT_RUMBLE frame. */
typedef struct {
    uint8_t sync[2], command;
    uint8_t low_frequency, high_frequency; /* for the left and the right grip */
    uint8_t unused[26];
    uint8_t checksum;
} RumbleFrame;

_Static_assert(sizeof(VibrationRequest) == 4 && sizeof(RumbleFrame) == REPORT_SIZE,
               "rumble requests");

/* The shortest payloads of CMD_HAPTIC_STREAM, a flags byte and 24 samples,
 * and of CMD_HAPTIC_MODE. */
enum { STREAM_PACKET_SIZE = 25, MOTOR_REQUEST_SIZE = 3 };

/* The rumble levels the host asked for. The host's requests and
 * clear_output() write them; rumble_update() counts the hold down and copies
 * them into the tick's inputs. */
static struct {
    /* The inputs of the tick that rumble_update() last saw. A new level is
     * written into them at once. */
    Inputs *inputs;
    uint8_t left, right;
    /* The triggers' own levels, and that a CMD_VIBRATION gave them: one of
     * its two was not 0, in this request or in one before it that the levels
     * have not ended since. Until then the triggers follow the grips. */
    uint8_t lt, rt;
    bool direct;
    /* When the last such CMD_VIBRATION came; its levels end DIRECT_HOLD_MS
     * later. */
    uint32_t direct_start;
    /* Ticks until the levels of any other request fall back to 0. */
    uint16_t hold;
    /* The next non-zero rumble request is traced. Set by a request of all
     * zeroes. */
    bool trace_next;
    /* Rumble requests since the last traced one. */
    uint8_t requests;
    /* Timed requests since the last traced one. */
    uint16_t timed_requests;
} rumble = {.trace_next = true};

static void copy_levels(Inputs *inputs)
{
    if (!inputs)
        return;
    inputs->feedback.left = rumble.left;
    inputs->feedback.right = rumble.right;
    inputs->feedback.lt = rumble.lt;
    inputs->feedback.rt = rumble.rt;
    inputs->feedback.direct = rumble.direct;
}

void clear_output(void)
{
    rumble.hold = 0;
    rumble.left = 0;
    rumble.right = 0;
    rumble.lt = 0;
    rumble.rt = 0;
    rumble.direct = false;
    copy_levels(rumble.inputs);
}

/* The levels of a request. direct says that it gave the triggers theirs. */
static void set_levels(uint8_t left, uint8_t right, uint8_t lt, uint8_t rt, bool direct)
{
    if ((left || right || lt || rt) && ticks() < STARTUP_DELAY_MS)
        return;
    rumble.left = left;
    rumble.right = right;
    rumble.lt = lt;
    rumble.rt = rt;
    rumble.direct = direct;
    if (direct) {
        rumble.direct_start = ticks();
        rumble.hold = 0;
    } else {
        rumble.hold = HOLD_TICKS;
    }
    copy_levels(rumble.inputs);
}

RAM_CODE void rumble_update(Inputs *inputs)
{
    rumble.inputs = inputs;
    if (!device_status()->active || power_state() == DEVICE_STANDBY)
        clear_output();
    if (rumble.direct) {
        /* The triggers go back to following the grips, as in 7.1.5.4. */
        if ((uint32_t)(ticks() - rumble.direct_start) >= DIRECT_HOLD_MS)
            clear_output();
    } else if (rumble.hold && !--rumble.hold) {
        rumble.left = 0;
        rumble.right = 0;
    }
    copy_levels(inputs);
}

static void request_levels(uint8_t left, uint8_t right, uint8_t lt, uint8_t rt, bool direct)
{
    if (power_state() == DEVICE_STANDBY || !device_status()->active) {
        clear_output();
        return;
    }
    set_levels(left, right, lt, rt, direct);
}

void apply_rumble(const uint8_t *frame)
{
    const RumbleFrame *rumble_frame = (const RumbleFrame *)frame;
    request_levels(rumble_frame->low_frequency, rumble_frame->high_frequency, 0, 0, false);
}

int set_rumble(uint8_t cmd, const uint8_t *data, uint8_t size, uint8_t *reply)
{
    const VibrationRequest *request = (const VibrationRequest *)data;
    if (size < sizeof *request)
        return 0;
    /* A host that knows nothing of the trigger motors leaves their levels at
     * 0 and has the triggers follow the grips, as in 7.2.2.8. One that has
     * driven them keeps them, so that its 0 stops a trigger while a grip goes
     * on. */
    bool direct = rumble.direct || request->lt || request->rt;
    request_levels(request->left, request->right, request->lt, request->rt, direct);
    if (!(request->left | request->right | request->lt | request->rt)) {
        rumble.trace_next = true;
        rumble.requests = 0;
    } else if (rumble.trace_next || ++rumble.requests >= TRACED_RUMBLE) {
        rumble.requests = 0;
        rumble.trace_next = false;
        trace_log("M12 %u,%u,%u,%u", request->left, request->right, request->lt, request->rt);
    }
    return 0;
}

int timed_feedback(uint8_t cmd, const uint8_t *data, uint8_t size, uint8_t *reply)
{
    if (size < STREAM_PACKET_SIZE)
        return 0;
    timed_motor(data);
    if (++rumble.timed_requests >= TRACED_TIMED) {
        rumble.timed_requests = 0;
        /* d was whether a motor output was busy; none can be. */
        trace_log("M57 d=%u", 0u);
    }
    return 0;
}

int set_motor(uint8_t cmd, const uint8_t *data, uint8_t size, uint8_t *reply)
{
    if (size < MOTOR_REQUEST_SIZE)
        return reply_status(CMD_HAPTIC_MODE, REPLY_BAD_LENGTH, reply);
    HapticStatus rc = motor_control(data, size);
    uint8_t area = data[0], target = data[1], mode = data[2];
    trace_log("MOT53 area=%u target=%02X mode=%u rc=%d", area, target, mode, rc);
    return reply_status(CMD_HAPTIC_MODE, rc == HAPTIC_OK ? REPLY_OK : REPLY_BAD_VALUE, reply);
}
