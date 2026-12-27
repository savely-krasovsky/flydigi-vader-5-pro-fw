#include "bluetooth/hci.h"
#include "bluetooth/commands.h"
#include "reconstruction/ram.h"
#include "system/assert.h"
#include <stdarg.h>
#include <string.h>

static HciSend send_packet;

void hci_set_sender(HciSend send)
{
    send_packet = send;
}

void hci_send_acl(const uint8_t *data, unsigned size)
{
    send_packet(HCI_ACL, data, size);
}

/* Each PI32v2 argument slot holds one word. The H format accepts an
 * integer for Classic links and the address of a by-value copy for
 * LE Disconnect. Copy the slot representation without type punning. */
_Static_assert(sizeof(va_list) == sizeof(char *) && sizeof(unsigned) == 4, "PI32v2 word slots");

static inline unsigned hci_word(va_list *cursor)
{
    const unsigned *slot = (const unsigned *)*cursor;
    unsigned value;
    *cursor += sizeof value;
    __builtin_memcpy(&value, slot, sizeof value);
    return value;
}

/* Host commands use different field order and lengths from HCI events. */
static uint16_t encode_command(const HciCommand *command, uint8_t *packet, va_list args)
{
    enum { HEADER = 3, NAME = 248 };
    unsigned length = HEADER;
    /* The internal descriptors always supply a count (L or Y) before
     * any variable-length block (V, X or Z). */
    unsigned variable_count;
    packet[0] = command->opcode;
    packet[1] = command->opcode >> 8;
    for (const char *field = command->format; *field; ++field) {
        unsigned value;
        const uint8_t *address;
        switch (*field) {
            case '1':
            case '2':
            case 'H':
                value = hci_word(&args);
                packet[length++] = value;
                if (*field == '2')
                    packet[length++] = value >> 8;
                else if (*field == 'H') {
                    /* Unlike an ACL header the command carries all 16 bits. */
                    uint16_t handle = value;
                    packet[length++] = handle >> 8;
                }
                break;
            case '3':
            case '4':
                value = va_arg(args, unsigned);
                packet[length++] = value;
                packet[length++] = value >> 8;
                packet[length++] = value >> 16;
                if (*field == '4')
                    packet[length++] = value >> 24;
                break;
            case 'B':
                address = va_arg(args, const uint8_t *);
                packet[length++] = address[5];
                packet[length++] = address[4];
                packet[length++] = address[3];
                packet[length++] = address[2];
                packet[length++] = address[1];
                packet[length++] = address[0];
                break;
            case 'D':
                memcpy(packet + length, va_arg(args, const uint8_t *), 8);
                length += 8;
                break;
            case 'E':
                memcpy(packet + length, va_arg(args, const uint8_t *), 240);
                length += 240;
                break;
            case 'L':
                variable_count = va_arg(args, unsigned);
                break;
            case 'N': {
                const char *name = va_arg(args, const char *);
                uint16_t count = strlen(name);
                if (count > NAME)
                    count = NAME;
                memcpy(packet + length, name, count);
                if (count < NAME)
                    memset(packet + (length + count), 0, NAME - count);
                length += NAME;
                break;
            }
            case 'P':
                memcpy(packet + length, va_arg(args, const uint8_t *), 16);
                length += 16;
                break;
            case 'V':
            case 'Z':
                memcpy(packet + length, va_arg(args, const uint8_t *), variable_count);
                length += variable_count;
                break;
            case 'X': {
                const uint8_t *words = va_arg(args, const uint8_t *);
                variable_count *= 4;
                memcpy(packet + length, words, variable_count);
                length += variable_count;
                break;
            }
            case 'Y':
                variable_count = va_arg(args, unsigned);
                packet[length++] = variable_count;
                break;
        }
    }
    packet[2] = length - HEADER;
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
    controller.flags &= ~PEER_CONNECTING;
    switch (controller.mode) {
        case MODE_FIXED_CLOCK:
            return hci_command(&create_connection, controller.peer_address, 0xcc18, 1, 0, 0xe433,
                               ALLOW_ROLE_SWITCH);
        case MODE_BLUETOOTH:
            return hci_command(&create_connection, controller.peer_address, 0x3318, 0, 0, 0,
                               ALLOW_ROLE_SWITCH);
        default:
            return hci_command(&create_connection, controller.peer_address, 0x3306, 0, 0, 0,
                               ALLOW_ROLE_SWITCH);
    }
}

unsigned bluetooth_disconnect(void)
{
    enum { REMOTE_USER_TERMINATED = 0x13 };
    return hci_command(&hci_commands[DISCONNECT], controller.connection_handle,
                       REMOTE_USER_TERMINATED);
}
