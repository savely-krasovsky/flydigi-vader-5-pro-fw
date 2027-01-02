#ifndef SI_BLUETOOTH_COMMANDS_H
#define SI_BLUETOOTH_COMMANDS_H

#include "btstack/bluetooth.h"

_Static_assert(sizeof(hci_cmd_t) == 8 && _Alignof(hci_cmd_t) == 4, "HCI command");
_Static_assert(__builtin_offsetof(hci_cmd_t, opcode) == 0 &&
                   _Generic(((hci_cmd_t *)0)->opcode, uint16_t: 1, default: 0),
               "HCI command opcode");
_Static_assert(__builtin_offsetof(hci_cmd_t, format) == 4 &&
                   _Generic(((hci_cmd_t *)0)->format, const char *: 1, default: 0),
               "HCI command format");
_Static_assert(HCI_COMMAND_DATA_PACKET == 1 && HCI_ACL_DATA_PACKET == 2 && HCI_EVENT_PACKET == 4,
               "H4 packet types");

/* The format has a letter for each argument:
 * 1 to 4   an integer of that many bytes
 * H        a connection handle
 * B        an address, which goes out reversed
 * D, P, E  a block of 8, 16 or 240 bytes
 * N        a string, padded to 248 bytes
 * L        the size of the next block, which itself is not sent
 * Y        the same, but sent
 * V, Z     a block of that size
 * X        a block of that many words
 * Pointers are const uint8_t *, for N const char *. */
unsigned hci_command(const hci_cmd_t *command, ...);

typedef enum {
    DISCONNECT,
    ACCEPT_CONNECTION,
    LINK_KEY_REPLY,
    LINK_KEY_NEGATIVE_REPLY,
    PIN_CODE_REPLY,
    CHANGE_PACKET_TYPE,
    REQUEST_AUTHENTICATION,
    SET_CONNECTION_ENCRYPTION,
    IO_CAPABILITY_REPLY,
    USER_CONFIRMATION_REPLY,
    SNIFF_MODE,
    WRITE_LINK_POLICY,
    WRITE_DEFAULT_LINK_POLICY,
    SET_EVENT_MASK,
    HCI_RESET,
    WRITE_LOCAL_NAME,
    READ_LOCAL_NAME,
    WRITE_ACCEPT_TIMEOUT,
    WRITE_PAGE_TIMEOUT,
    WRITE_SCAN_ENABLE,
    WRITE_PAGE_SCAN_ACTIVITY,
    WRITE_INQUIRY_SCAN_ACTIVITY,
    WRITE_DEVICE_CLASS,
    WRITE_INQUIRY_SCAN_TYPE,
    WRITE_INQUIRY_MODE,
    WRITE_PAGE_SCAN_TYPE,
    WRITE_EXTENDED_INQUIRY_RESPONSE,
    WRITE_SIMPLE_PAIRING_MODE,
    WRITE_INQUIRY_TX_POWER,
    READ_LOCAL_VERSION,
    READ_BUFFER_SIZE,
    READ_BT_ADDRESS,
    LE_SET_EVENT_MASK,
    LE_READ_BUFFER_SIZE,
    LE_SET_ADV_PARAMETERS,
    LE_SET_ADV_DATA,
    LE_SET_SCAN_RESPONSE,
    LE_SET_ADV_ENABLE,
    LE_LONG_TERM_KEY_REPLY,
    HCI_DESCRIPTOR_COUNT
} CommandIndex;

/* The application supplies the command descriptors used by its host. */
extern const hci_cmd_t create_connection;
extern const hci_cmd_t hci_commands[HCI_DESCRIPTOR_COUNT];
extern const char opcode_only[];
extern const char handle_four_words[];

#endif
