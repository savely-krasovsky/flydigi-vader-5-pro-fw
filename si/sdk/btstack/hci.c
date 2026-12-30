#include "btstack/hci.h"
#include "btstack/host.h"
#include "base/state.h"
#include "btctrler/bytes.h"
#include "btstack/commands.h"
#include "btctrler/hci_codes.h"
#include "kernel/assert.h"
#include "system/connection.h"
#include <stdarg.h>
#include <string.h>

const char handle_four_words[] = "H2222";
const char opcode_only[] = "1";

MODULE_STATE HciSend send_packet;

void hci_set_sender(HciSend send)
{
    send_packet = send;
}

void hci_send_acl(const uint8_t *data, uint16_t size)
{
    send_packet(HCI_ACL_DATA_PACKET, data, size);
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

static uint16_t encode_command(const hci_cmd_t *command, uint8_t *packet, va_list args)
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

unsigned hci_command(const hci_cmd_t *command, ...)
{
    uint8_t packet[256];
    va_list args;
    va_start(args, command);
    uint16_t length = encode_command(command, packet, args);
    va_end(args);
    BR23_ASSERT(length <= sizeof packet);
    send_packet(HCI_COMMAND_DATA_PACKET, packet, length);
    return length;
}

unsigned bluetooth_disconnect(void)
{
    return hci_command(&hci_commands[DISCONNECT], connection_state()->handle,
                       HCI_REMOTE_USER_TERMINATED);
}
