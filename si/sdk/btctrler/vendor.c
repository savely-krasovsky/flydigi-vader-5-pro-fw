#include "sdk/btctrler/vendor.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/radio_test.h"
#include "include_lib/btctrler/search.h"
#include "sdk/btctrler/transport.h"
#include <string.h>

/* The low ten bits of an HCI opcode, and the commands of the vendor group. */
enum { COMMAND_MASK = 0x3ff };
enum { HARMONY = 0, FCC_PARAMETERS = 1, RANDOM_PAGE = 2 };

static const uint8_t harmony_response[12] = {
    5, 0, 0, 0, 0xbf, 0xee, 0x7a, 0x27, 0x34, 0x32, 0xda, 0xaf,
};

/* The offsets of a Harmony command. Bytes on the wire are little-endian. */
enum {
    HARMONY_TYPE = 1,
    HARMONY_VARIABLE = 7,
    HARMONY_STATUS = 9,
    HARMONY_VALUE = 11,
    HARMONY_ARRAY = 13,
    HARMONY_KEY_VALUE = 17,
};
enum { HARMONY_RESPONSE = 1 };

/* The low bytes of the variables that get an answer. The host tools that are
 * published know these three. The meaning of 0x59 is unknown. */
enum {
    HARMONY_STORED_KEY = 0x03,
    HARMONY_BUILD = 0x19,
    HARMONY_CHIP = 0x1a,
    HARMONY_UNKNOWN_59 = 0x59,
};

/* The keys read through HARMONY_STORED_KEY. Their meaning is unknown. */
enum { STORED_KEY_25C = 0x25c, STORED_KEY_28C = 0x28c };

/* The CSR Harmony interface returns the request with a response flag and
 * selected fields replaced. It uses a vendor event, without HCI credits. */
static void harmony_reply(uint8_t *data, unsigned length)
{
    uint8_t *value = data + HARMONY_VALUE;
    switch (data[HARMONY_VARIABLE]) {
        case HARMONY_BUILD:
            value[0] = hci_info.lmp_subversion;
            value[1] = hci_info.lmp_subversion >> 8;
            break;
        case HARMONY_CHIP:
            value[0] = 7; /* What chip this stands for is unknown. */
            break;
        case HARMONY_UNKNOWN_59:
            data[HARMONY_STATUS] = 1;
            break;
        case HARMONY_STORED_KEY:
            if (bt_read16(value, 0) == STORED_KEY_28C)
                data[HARMONY_KEY_VALUE] = 1;
            if (bt_read16(value, 0) == STORED_KEY_25C)
                memcpy(data + HARMONY_ARRAY, harmony_response, sizeof harmony_response);
            break;
        default:
            break;
    }
    data[HARMONY_TYPE] = HARMONY_RESPONSE;
    hci_event(HCI_EVENT_VENDOR, "LB", length, data);
}

int vendor_command(uint16_t opcode, uint8_t *parameters, unsigned length)
{
    if ((opcode & COMMAND_MASK) == HARMONY) {
        harmony_reply(parameters, length);
        return 1;
    }
    switch (opcode & COMMAND_MASK) {
        case FCC_PARAMETERS:
            radio_fcc_parameters(parameters);
            break;
        case RANDOM_PAGE:
            radio_random_page(parameters, bt_read32(parameters, 6));
            break;
        default:
            return 0;
    }
    hci_command_complete(opcode, opcode_only, 0);
    return 1;
}

int classic_vendor_command(uint16_t opcode, uint8_t *parameters)
{
    if ((opcode & COMMAND_MASK) != FCC_PARAMETERS)
        return 0;
    radio_fcc_parameters(parameters);
    hci_command_complete(opcode, opcode_only, 0);
    return 1;
}
