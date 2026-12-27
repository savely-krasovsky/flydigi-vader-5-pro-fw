#include "bluetooth/vendor.h"
#include "reconstruction/catalog.h"
#include "bluetooth/radio_test.h"
#include "bluetooth/random_page.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/transport.h"
#include <string.h>

enum { COMMAND_MASK = 0x3ff, HARMONY = 0, FCC_PARAMETERS = 1, RANDOM_PAGE = 2, VENDOR_EVENT = 255 };

static const uint8_t harmony_response[12] = {
    5, 0, 0, 0, 0xbf, 0xee, 0x7a, 0x27, 0x34, 0x32, 0xda, 0xaf,
};

/* The CSR Harmony interface returns the request with a response flag and
 * selected fields replaced. It uses a vendor event, without HCI credits. */
static void harmony_reply(uint8_t *data, unsigned length)
{
    /* Each single-byte field uses the ROM fill operation. Read the
     * version again for the high byte after the first fill. */
    switch (data[7]) {
        case 0x19:
            memset(data + 11, hci_info.lmp_subversion, 1);
            memset(data + 12, hci_info.lmp_subversion >> 8, 1);
            break;
        case 0x1a:
            memset(data + 11, 7, 1);
            break;
        case 0x59:
            memset(data + 9, 1, 1);
            break;
        case 3:
            if (data[11] == 0x8c && data[12] == 2)
                memset(data + 17, 1, 1);
            if (data[11] == 0x5c && data[12] == 2)
                memcpy(data + 13, harmony_response, sizeof harmony_response);
            break;
    }
    memset(data + 1, 1, 1);
    hci_event(VENDOR_EVENT, catalog.literals.vendor_fields, length, data);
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
    hci_command_complete(opcode, catalog.opcode_only, 0);
    return 1;
}

int classic_vendor_command(uint16_t opcode, uint8_t *parameters)
{
    if ((opcode & COMMAND_MASK) != FCC_PARAMETERS)
        return 0;
    radio_fcc_parameters(parameters);
    hci_command_complete(opcode, catalog.opcode_only, 0);
    return 1;
}
