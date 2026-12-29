#include "include_lib/btstack/hci.h"
#include "base/state.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "kernel/assert.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "system/peers.h"
#include <stdarg.h>
#include <string.h>

MODULE_STATE HciSend send_packet;

void hci_set_sender(HciSend send)
{
    send_packet = send;
}

void hci_send_acl(const uint8_t *data, uint16_t size)
{
    send_packet(HCI_ACL, data, size);
}

_Static_assert(sizeof(va_list) == sizeof(char *) && sizeof(unsigned) == 4, "PI32v2 word slots");

/* An argument of one word. A handle can also be a LeHandle, which is not an
 * integer for va_arg. */
static inline unsigned next_word(va_list *cursor)
{
    const unsigned *slot = (const unsigned *)*cursor;
    unsigned value;
    *cursor += sizeof value;
    __builtin_memcpy(&value, slot, sizeof value);
    return value;
}

enum { COMMAND_HEADER = 3, NAME_BYTES = 248 };

static void append_name(uint8_t *field, const char *name)
{
    uint16_t length = strlen(name);
    if (length > NAME_BYTES)
        length = NAME_BYTES;
    memcpy(field, name, length);
    if (length < NAME_BYTES)
        memset(field + length, 0, NAME_BYTES - length);
}

static unsigned append_block(uint8_t *field, const uint8_t *block, unsigned size)
{
    memcpy(field, block, size);
    return size;
}

static uint16_t encode_command(const HciCommand *command, uint8_t *packet, va_list args)
{
    unsigned length = COMMAND_HEADER;
    unsigned variable_size = 0;
    packet[0] = command->opcode;
    packet[1] = command->opcode >> 8;
    for (const char *field = command->format; *field; ++field) {
        switch (*field) {
            case '1':
            case '2':
            case '3':
            case '4':
            case 'H': {
                unsigned size = *field == 'H' ? sizeof(uint16_t) : (unsigned)(*field - '0');
                unsigned value = next_word(&args);
                for (unsigned i = 0; i < size; ++i)
                    packet[length++] = value >> (8 * i);
                break;
            }
            case 'B': {
                const uint8_t *address = va_arg(args, const uint8_t *);
                for (unsigned i = BT_ADDRESS_BYTES; i--;)
                    packet[length++] = address[i];
                break;
            }
            case 'N':
                append_name(packet + length, va_arg(args, const char *));
                length += NAME_BYTES;
                break;
            case 'L':
                variable_size = va_arg(args, unsigned);
                break;
            case 'Y':
                variable_size = va_arg(args, unsigned);
                packet[length++] = variable_size;
                break;
            case 'D':
                length += append_block(packet + length, va_arg(args, const uint8_t *), 8);
                break;
            case 'P':
                length += append_block(packet + length, va_arg(args, const uint8_t *), 16);
                break;
            case 'E':
                length += append_block(packet + length, va_arg(args, const uint8_t *), 240);
                break;
            case 'X':
                variable_size *= sizeof(uint32_t);
                length +=
                    append_block(packet + length, va_arg(args, const uint8_t *), variable_size);
                break;
            case 'V':
            case 'Z':
                length +=
                    append_block(packet + length, va_arg(args, const uint8_t *), variable_size);
                break;
            default:
                break;
        }
    }
    packet[2] = length - COMMAND_HEADER;
    return length;
}

unsigned hci_command(const HciCommand *command, ...)
{
    uint8_t packet[256];
    va_list args;
    va_start(args, command);
    uint16_t length = encode_command(command, packet, args);
    va_end(args);
    BR23_ASSERT(length <= sizeof packet);
    send_packet(HCI_COMMAND, packet, length);
    return length;
}

unsigned bluetooth_connect(void)
{
    enum { ALLOW_ROLE_SWITCH = 1 };
    /* The page scan repetition mode is R0 or R1. A clock offset counts only with
     * its top bit set. */
    enum { SCAN_R0 = 0, SCAN_R1 = 1, OFFSET_VALID = 0x8000, OFFSET = 0x6433 };
    enum {
        ALL_BASIC = HCI_DM1 | HCI_DH1 | HCI_DM3 | HCI_DH3 | HCI_DM5 | HCI_DH5,
        SHORT_BASIC_OR_EDR = HCI_DM1 | HCI_DH1 | HCI_NO_LONG_EDR,
        SHORT_BASIC_ONLY = HCI_NO_2_DH1 | HCI_NO_3_DH1 | HCI_NO_LONG_EDR
    };
    const uint8_t *peer = peers_state()->address;
    link_flags_clear(PEER_CONNECTING);
    switch (mode_state()->mode) {
        case MODE_FIXED_CLOCK:
            return hci_command(&create_connection, peer, ALL_BASIC, SCAN_R1, 0,
                               OFFSET_VALID | OFFSET, ALLOW_ROLE_SWITCH);
        case MODE_BLUETOOTH:
            return hci_command(&create_connection, peer, SHORT_BASIC_OR_EDR, SCAN_R0, 0, 0,
                               ALLOW_ROLE_SWITCH);
        default:
            return hci_command(&create_connection, peer, SHORT_BASIC_ONLY, SCAN_R0, 0, 0,
                               ALLOW_ROLE_SWITCH);
    }
}

unsigned bluetooth_disconnect(void)
{
    return hci_command(&hci_commands[DISCONNECT], connection_state()->handle,
                       HCI_REMOTE_USER_TERMINATED);
}
