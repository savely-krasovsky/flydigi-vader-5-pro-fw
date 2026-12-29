#ifndef SI_BLUETOOTH_LINK_CONTROL_H
#define SI_BLUETOOTH_LINK_CONTROL_H

#include "sdk/btctrler/lmp.h"

/* The unit of the inquiry length. */
enum { INQUIRY_UNIT_MS = 1280 };

/* HCI opcodes as delivered to the link manager, including host replies. */
enum HciLinkCommand {
    HCI_INQUIRY = 0x0401,
    HCI_INQUIRY_CANCEL = 0x0402,
    HCI_CREATE_CONNECTION = 0x0405,
    HCI_DISCONNECT = 0x0406,
    HCI_ACCEPT_CONNECTION = 0x0409,
    HCI_REJECT_CONNECTION = 0x040a,
    HCI_LINK_KEY_REPLY = 0x040b,
    HCI_LINK_KEY_NEGATIVE_REPLY = 0x040c,
    HCI_PIN_REPLY = 0x040d,
    HCI_PIN_REJECT = 0x040e,
    HCI_AUTHENTICATION_REQUESTED = 0x0411,
    HCI_SET_CONNECTION_ENCRYPTION = 0x0413,
    HCI_REMOTE_NAME_REQUEST = 0x0419,
    HCI_READ_REMOTE_FEATURES = 0x041b,
    HCI_READ_REMOTE_EXTENDED_FEATURES = 0x041c,
    HCI_READ_CLOCK_OFFSET = 0x041f,
    HCI_ACCEPT_SYNCHRONOUS_CONNECTION = 0x0429,
    HCI_IO_CAPABILITY_REPLY = 0x042b,
    HCI_USER_CONFIRMATION_REPLY = 0x042c,
    HCI_USER_CONFIRMATION_NEGATIVE_REPLY = 0x042d,
    HCI_USER_PASSKEY_REPLY = 0x042e,
    HCI_USER_PASSKEY_NEGATIVE_REPLY = 0x042f,
    HCI_SEND_KEYPRESS_NOTIFICATION = 0x0c60,
};

int classic_link_control(uint16_t opcode, uint8_t *parameters);
void lmp_address_request(const uint8_t *address, const LmpRequest *request);
void lmp_handle_request(const uint8_t *parameters, const LmpRequest *request);

#endif
