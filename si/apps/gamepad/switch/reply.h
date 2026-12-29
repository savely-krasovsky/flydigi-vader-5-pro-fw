#ifndef SI_SWITCH_REPLY_H
#define SI_SWITCH_REPLY_H

#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/switch/subcommand.h"

enum {
    GET_CONTROLLER_STATE = 0x00,
    MANUAL_PAIRING = 0x01,
    DEVICE_INFO = 0x02,
    REPORT_MODE = 0x03,
    TRIGGER_TIME = 0x04,
    GET_PAGE_LIST_STATE = 0x05,
    HCI_STATE = 0x06,
    RESET_PAIRING = 0x07,
    SHIPMENT_STATE = 0x08,
    READ_SPI = 0x10,
    WRITE_SPI = 0x11,
    ERASE_SPI = 0x12,
    RESET_MCU = 0x20,
    MCU_CONFIG = 0x21,
    MCU_STATE = 0x22,
    SET_DATA = 0x24,
    RESET_DATA = 0x25,
    SET_MCU_DATA = 0x28,
    GET_MCU_DATA = 0x29,
    WRITE_GPIO_PORT2 = 0x2a,
    QUERY_MCU_DATA = 0x2b,
    PLAYER_LIGHTS = 0x30,
    GET_PLAYER_LIGHTS = 0x31,
    HOME_LIGHT = 0x38,
    IMU_ENABLE = 0x40,
    IMU_SENSITIVITY = 0x41,
    WRITE_IMU = 0x42,
    READ_IMU = 0x43,
    RUMBLE_ENABLE = 0x48,
    GET_VOLTAGE = 0x50,
    WRITE_GPIO_PORT1 = 0x51,
    READ_GPIO_PORT1 = 0x52
};

/* SwitchReply.ack. The low bits name the kind of data that follows. */
enum {
    ACK_PLAIN = 0x80,
    ACK_PAIRING = 0x81,
    ACK_DEVICE = 0x82,
    ACK_TRIGGER = 0x83,
    ACK_SPI = 0x90,
    ACK_MCU = 0xa0
};

void switch_copy_payload(void *dest, const void *source, unsigned count);

/* Start a reply: its length, the HID header and one of the templates below. */
void switch_reply_prepare(SwitchSession *session, SwitchReplyPacket *packet,
                          const SwitchReply *pattern);
/* Start a reply that has nothing but the acknowledgement of a command. */
void switch_reply_command(SwitchSession *session, SwitchReplyPacket *packet, uint8_t command);
void switch_reply_mode(SwitchSession *session, SwitchReplyPacket *packet);
void switch_reply_device(SwitchSession *session, SwitchReplyPacket *packet);

/* Add the battery, the buttons and the sticks. */
void switch_reply_sample(SwitchReplyPacket *packet);

/* Hand the reply to the endpoint, or to the ACL queue. */
void switch_reply_usb(SwitchSession *session, const SwitchReply *reply);
void switch_reply_acl(const SwitchReplyPacket *packet);
/* Sample the input and send the reply over the transport in use then. */
void switch_reply_send(SwitchSession *session, SwitchReplyPacket *packet);

extern const SwitchReply pairing_reply;
extern const SwitchReply command_reply;
extern const SwitchReply device_reply;
extern const SwitchReply mcu_reply;

#endif
