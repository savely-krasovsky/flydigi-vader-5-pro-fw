#ifndef SI_SWITCH_SESSION_H
#define SI_SWITCH_SESSION_H

#include "switch/calibration.h"
#include "switch/mcu.h"
#include "switch/rumble.h"
#include <stdbool.h>
#include <stdint.h>

enum { MCU_MAILBOX_BYTES = 100 };

typedef struct {
    uint8_t subcommand;
    uint8_t report_id;
    uint8_t usb;
    uint8_t report_mode;
    uint8_t hid_length;
    uint8_t startup;
    uint8_t reply_pending;
    uint8_t suspend_reply;
    volatile uint8_t imu_enabled;
    uint8_t mcu_mode;
    McuResponse mcu;
    uint8_t mcu_length;
    uint8_t mcu_mailbox[MCU_MAILBOX_BYTES];
    NfcTransfer nfc;
    uint8_t tag[NFC_TAG_SIZE];
    SwitchUser user;
    SwitchFactory factory;
    SwitchColors colors;
    RumblePacket rumble;
} SwitchSession;

const SwitchSession *switch_state(void);
void switch_set_usb(uint8_t value);
void switch_set_report_id(uint8_t value);
void switch_set_startup(uint8_t value);
void switch_set_hid_length(uint8_t value);
void switch_set_report_mode(uint8_t value);

/* Count one tick down. True on the tick that ends the wait. */
bool switch_count_startup(void);

#endif
