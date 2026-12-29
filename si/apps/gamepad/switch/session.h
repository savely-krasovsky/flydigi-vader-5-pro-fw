#ifndef SI_SWITCH_SESSION_H
#define SI_SWITCH_SESSION_H

#include "apps/gamepad/switch/calibration.h"
#include "apps/gamepad/switch/mcu.h"
#include "apps/gamepad/switch/rumble.h"
#include <stdbool.h>
#include <stdint.h>

enum { MCU_MAILBOX_BYTES = 100 };

/* What the pad remembers of a console. session.c has the only one, and the
 * other files of si/apps/gamepad/switch get a pointer to it. */
typedef struct SwitchSession {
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
    /* Nothing reads the rest. The comparison with the factory image watches
     * it to see the order of the two motors, and when a request for a page
     * is sampled. */
    uint8_t motor_level;
    struct {
        uint16_t address;
        uint8_t length;
    } page;
} SwitchSession;

const SwitchSession *switch_state(void);
void switch_set_usb(uint8_t value);
void switch_set_report_id(uint8_t value);
void switch_set_startup(uint8_t value);
void switch_set_hid_length(uint8_t value);
void switch_set_report_mode(uint8_t value);

/* Count one tick down. True on the tick that ends the wait. */
bool switch_count_startup(void);

/* Take what the console has asked since the last tick. */
void switch_requests(void);
/* Send the input in the standard report, over the transport in use. */
void switch_send_standard(void);
/* Answer the first request of the USB handshake. */
void hid_send_address(void);
/* Take a report of the host on the cable. */
void switch_usb_output(const uint8_t *report);
/* Fill both pages that the console reads as SPI flash. */
void switch_load_calibration(void);

#endif
