#ifndef SI_SWITCH_REPLY_H
#define SI_SWITCH_REPLY_H

#include "switch/subcommand.h"
#include <stdbool.h>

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
    READ_GPIO_PORT1 = 0x52,
};

void switch_copy_payload(void *dest, const void *source, unsigned count);
void switch_mode_reply(SwitchReplyPacket *packet);
void switch_pair_peer(const SwitchPairingRequest *request);
bool switch_pair_matches(const SwitchPairingRequest *request);
void switch_pair_data(SwitchReply *reply);
void switch_device_address(SwitchReply *reply);
void switch_save_user(uint8_t *dest, const uint8_t *bytes, uint8_t *reply, unsigned length);

extern const SwitchReply pairing_reply;
extern const SwitchReply command_reply;
extern const SwitchReply device_reply;
extern const SwitchReply mcu_reply;

#endif
