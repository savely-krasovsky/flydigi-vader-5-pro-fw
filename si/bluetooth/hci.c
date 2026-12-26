#include "bluetooth/hci.h"
#include "bluetooth/commands.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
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

/* Only internal descriptors select the fields in this encoder. The host
 * command language has different byte order and lengths from HCI events. */
unsigned hci_command(const HciCommand *command, ...)
{
    enum { HEADER = 3, NAME = 248 };
    uint8_t packet[256];
    unsigned length = HEADER, variable = 0;
    va_list args;
    va_start(args, command);
    packet[0] = command->opcode;
    packet[1] = command->opcode >> 8;
    for (const char *field = command->format; *field; ++field) {
        unsigned value;
        const uint8_t *address;
        switch (*field) {
            case '1':
            case '2':
            case 'H':
                value = va_arg(args, unsigned);
                packet[length++] = value;
                if (*field == 'H' || *field == '2')
                    packet[length++] = value >> 8;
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
                for (int i = 5; i >= 0; --i)
                    packet[length++] = address[i];
                break;
            case 'D':
                memcpy(packet + length, va_arg(args, const uint8_t *), 8);
                length += 8;
                break;
            case 'E':
                memcpy(packet + length, va_arg(args, const uint8_t *), 240);
                length += 240;
                break;
            case 'P':
                memcpy(packet + length, va_arg(args, const uint8_t *), 16);
                length += 16;
                break;
            case 'N': {
                const char *name = va_arg(args, const char *);
                uint16_t count = strlen(name);
                if (count > NAME)
                    count = NAME;
                memcpy(packet + length, name, count);
                if (count < NAME)
                    memset(packet + length + count, 0, NAME - count);
                length += NAME;
                break;
            }
            case 'L':
                variable = va_arg(args, unsigned);
                break;
            case 'Y':
                variable = va_arg(args, unsigned);
                packet[length++] = variable;
                break;
            case 'X':
                variable *= 4;
                /* fall through */
            case 'V':
            case 'Z':
                memcpy(packet + length, va_arg(args, const uint8_t *), variable);
                length += variable;
                break;
        }
    }
    va_end(args);
    packet[2] = length - HEADER;
    if (length > sizeof packet) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    send_packet(HCI_COMMAND, packet, length);
    return length;
}

unsigned bluetooth_connect(void)
{
    enum { FIXED_CLOCK_MODE = 15, ALLOW_ROLE_SWITCH = 1 };
    controller.flags &= ~PEER_CONNECTING;
    if (controller.mode == FIXED_CLOCK_MODE)
        return hci_command(&create_connection, controller.peer_address, 0xcc18, 1, 0, 0xe433,
                           ALLOW_ROLE_SWITCH);
    unsigned types = controller.mode == MODE_BLUETOOTH ? 0x3318 : 0x3306;
    return hci_command(&create_connection, controller.peer_address, types, 0, 0, 0,
                       ALLOW_ROLE_SWITCH);
}

unsigned bluetooth_disconnect(void)
{
    enum { REMOTE_USER_TERMINATED = 0x13 };
    return hci_command(&hci_commands[DISCONNECT], controller.connection_handle,
                       REMOTE_USER_TERMINATED);
}
