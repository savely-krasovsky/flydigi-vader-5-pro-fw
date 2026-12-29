#include "apps/gamepad/switch/acknowledge.h"
#include "driver/charger_detect.h"
#include "apps/gamepad/input/reports.h"
#include "apps/gamepad/switch/reply.h"
#include "apps/gamepad/switch/report_input.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/power/battery.h"

/* Subcommand replies use the charger state. Periodic reports consult the
 * filtered charge level instead. */
void switch_reply_input(SwitchReplyPacket *packet)
{
    uint8_t *input = (uint8_t *)&packet->reply.input;
    const uint8_t *state = (const uint8_t *)&gamepad_reports()->switch_input;
    for (unsigned i = 0; i < sizeof packet->reply.input; ++i)
        input[i] = state[i];
    if (charger_active()) {
        packet->reply.input.shared |= CHARGING_GRIP;
        if (battery_state()->charge_status != CHARGE_STATUS_FULL)
            packet->reply.battery |= BATTERY_CHARGING;
    }
}

void switch_acknowledge(SwitchSession *session)
{
    enum { UNUSED_COMMAND = 3 };
    uint8_t buffer[SWITCH_PACKET_CAPACITY];
    SwitchReplyPacket *packet = (SwitchReplyPacket *)buffer;
    switch_reply_prepare(session, packet, &command_reply);
    /* A new output can replace the command while the reply is prepared.
     * This reply names the command that is pending now. */
    packet->reply.command = session->subcommand;
    /* A Pro Controller sends this with the commands it does not use. */
    packet->reply.data[0] = UNUSED_COMMAND;
    switch_reply_send(session, packet);
}
