#include "apps/gamepad/switch/subcommand.h"
#include "include_lib/btstack/hci.h"
#include "apps/gamepad/switch/acknowledge.h"
#include "apps/gamepad/switch/pairing.h"
#include "apps/gamepad/switch/reply.h"
#include "apps/gamepad/switch/request.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/switch/spi_page.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/lighting/indicator.h"

/* The first argument of MCU_CONFIG that sets the mode of the MCU. */
enum { MCU_SET_MODE = 0x21 };
/* The argument of MCU_STATE. */
enum { MCU_SUSPEND = 0, MCU_WAKE = 1 };

static const SwitchOutput *wired(const uint8_t *frame)
{
    return (const SwitchOutput *)frame;
}

static const SwitchOutput *wireless(const uint8_t *frame)
{
    return (const SwitchOutput *)(frame + SWITCH_ACL_PREFIX);
}

/* A new output may replace this byte while the response is
 * being handed to the endpoint or to the ACL queue. */
static uint8_t read_argument(const volatile SwitchOutput *output)
{
    return output->data[0];
}

/* On USB the mailbox becomes ready before the mode changes.
 * On ACL the report flags are set before sending. */
static void select_mode(SwitchSession *session, SwitchReplyPacket *packet, const uint8_t *frame)
{
    switch_reply_mode(session, packet);
    switch_reply_sample(packet);
    if (session->usb) {
        switch_reply_usb(session, &packet->reply);
        uint8_t mode = read_argument(wired(frame));
        if (mode == SWITCH_STANDARD || mode == SWITCH_EXTENDED)
            session->report_id = mode;
        return;
    }
    uint8_t mode = read_argument(wireless(frame));
    if (mode == SWITCH_EXTENDED) {
        session->report_id = SWITCH_EXTENDED;
        report_flags_set(EXTENDED_REQUEST);
    } else if (mode == SWITCH_STANDARD) {
        session->report_id = SWITCH_STANDARD;
        report_flags_set(STANDARD_REQUEST);
    }
    switch_reply_acl(packet);
}

static void configure_mcu(SwitchSession *session, SwitchReplyPacket *packet, const uint8_t *frame)
{
    enum { STATUS_BYTES = 8 };
    SwitchReply *reply = &packet->reply;
    switch_reply_prepare(session, packet, &mcu_reply);
    switch_reply_sample(packet);
    if (session->usb) {
        switch_reply_usb(session, reply);
        return;
    }
    const SwitchOutput *output = wireless(frame);
    if (output->data[0] == MCU_SET_MODE) {
        session->mcu_mode = output->data[2];
        if (session->mcu_mode == MCU_MODE_NFC)
            switch_copy_payload(reply->data, &session->mcu, STATUS_BYTES);
    }
    switch_reply_acl(packet);
}

static void set_mcu_state(SwitchSession *session, SwitchReplyPacket *packet, const uint8_t *frame)
{
    switch_reply_command(session, packet, MCU_STATE);
    switch_reply_sample(packet);
    if (session->usb) {
        switch_reply_usb(session, &packet->reply);
        return;
    }
    uint8_t state = wireless(frame)->data[0];
    if (state == MCU_SUSPEND) {
        session->report_mode = 0;
    } else if (state == MCU_WAKE && session->report_id == SWITCH_EXTENDED) {
        report_flags_set(MCU_RESUME);
        session->report_mode = 1;
    }
    switch_reply_acl(packet);
}

static void set_player_lights(SwitchSession *session, SwitchReplyPacket *packet,
                              const uint8_t *frame)
{
    switch_reply_command(session, packet, PLAYER_LIGHTS);
    switch_reply_sample(packet);
    if (session->usb) {
        indicator_set_profile_mask(read_argument(wired(frame)));
        switch_reply_usb(session, &packet->reply);
    } else {
        indicator_set_profile_mask(read_argument(wireless(frame)));
        switch_reply_acl(packet);
    }
    link_flags_set(PEER_LINKED);
    indicator_set_mode(INDICATOR_RUNNING);
    session->startup = 0;
}

/* The argument shows for a moment only: the motion data is always on. */
static void enable_motion(SwitchSession *session, SwitchReplyPacket *packet, const uint8_t *frame)
{
    switch_reply_command(session, packet, IMU_ENABLE);
    switch_reply_sample(packet);
    if (session->usb) {
        session->imu_enabled = read_argument(wired(frame)) != 0;
        switch_reply_usb(session, &packet->reply);
        if (connection_state()->disconnect_pending) {
            connection_set_hid_ready(0);
            connection_set_disconnect_pending(0);
            bluetooth_disconnect();
        }
    } else {
        session->imu_enabled = read_argument(wireless(frame)) != 0;
        switch_reply_acl(packet);
    }
    session->imu_enabled = 1;
}

/* A zero argument puts the controller to sleep. */
static void set_power_state(SwitchSession *session, SwitchReplyPacket *packet, const uint8_t *frame)
{
    switch_reply_command(session, packet, HCI_STATE);
    switch_reply_sample(packet);
    if (session->usb) {
        switch_reply_usb(session, &packet->reply);
        if (!read_argument(wired(frame)))
            session->suspend_reply = 1;
        return;
    }
    switch_reply_acl(packet);
    if (!read_argument(wireless(frame))) {
        bluetooth_disconnect();
        policy_set_wired_requested(1);
        connection_set_disconnect_pending(0);
        connection_set_hid_ready(0);
    }
}

void switch_subcommand(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level,
                       const uint8_t *frame)
{
    uint8_t buffer[SWITCH_PACKET_CAPACITY];
    SwitchReplyPacket *packet = (SwitchReplyPacket *)buffer;
    /* Dispatch once. A new output can replace the pending command while
     * the reply is being prepared. Each handler uses its own command ID. */
    switch (session->subcommand) {
        case MANUAL_PAIRING:
            switch_pair(session, packet, &wired(frame)->pairing);
            return;
        case DEVICE_INFO:
            switch_reply_device(session, packet);
            switch_reply_send(session, packet);
            return;
        case TRIGGER_TIME:
            switch_reply_command(session, packet, TRIGGER_TIME);
            packet->reply.ack = ACK_TRIGGER;
            switch_reply_send(session, packet);
            return;
        case SHIPMENT_STATE:
            switch_reply_command(session, packet, SHIPMENT_STATE);
            switch_reply_send(session, packet);
            return;
        case HOME_LIGHT:
            switch_reply_command(session, packet, HOME_LIGHT);
            switch_reply_send(session, packet);
            return;
        case WRITE_SPI:
            switch_write_page(session, packet, frame);
            return;
        case HCI_STATE:
            set_power_state(session, packet, frame);
            return;
        case READ_IMU:
            /* The console gets no reply at all. */
            return;

        /* These reports carry rumble data next to the command. */
        case REPORT_MODE:
            select_mode(session, packet, frame);
            break;
        case READ_SPI:
            switch_read_page(session, packet, frame);
            break;
        case MCU_CONFIG:
            configure_mcu(session, packet, frame);
            break;
        case MCU_STATE:
            set_mcu_state(session, packet, frame);
            break;
        case PLAYER_LIGHTS:
            set_player_lights(session, packet, frame);
            break;
        case IMU_ENABLE:
            enable_motion(session, packet, frame);
            break;
        case RUMBLE_ENABLE:
            switch_reply_command(session, packet, RUMBLE_ENABLE);
            switch_reply_send(session, packet);
            break;

        /* The commands that this pad only acknowledges, and unknown IDs. */
        case GET_CONTROLLER_STATE:
        case GET_PAGE_LIST_STATE:
        case RESET_PAIRING:
        case ERASE_SPI:
        case RESET_MCU:
        case SET_DATA:
        case RESET_DATA:
        case SET_MCU_DATA:
        case GET_MCU_DATA:
        case WRITE_GPIO_PORT2:
        case QUERY_MCU_DATA:
        case GET_PLAYER_LIGHTS:
        case IMU_SENSITIVITY:
        case WRITE_IMU:
        case GET_VOLTAGE:
        case WRITE_GPIO_PORT1:
        case READ_GPIO_PORT1:
        default:
            switch_acknowledge(session);
            return;
    }
    switch_rumble_receive(session, wireless_level, usb_level, frame);
}
