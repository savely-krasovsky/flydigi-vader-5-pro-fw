#include "sdk/btctrler/classic_device.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btstack/commands.h"
#include "sdk/btctrler/controller_log.h"
#include "sdk/btctrler/dispatch.h"
#include "include_lib/btctrler/format.h"
#include "sdk/btctrler/lmp_feature.h"
#include "sdk/btctrler/lmp_scan.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/transport.h"
#include "kernel/assert.h"
#include "kernel/heap.h"
#include <stdbool.h>
#include <string.h>

/* The BR23 controller retains the earlier family name in its defaults. */
ClassicDevice classic_device = {
    .drift = 250,
    .jitter = 10,
    .name = "JL-BR22",
    .version = "br22xx\x11\x22\x33\x44\x55\x66\xaa\xbb",
    .supervision_timeout = 8000,
    .page_timeout = 8000,
    .response = {.repetition = 1, .enabled = 1, .packet_type = PACKET_DM1},
    .local = {0xcb, 0x35, 0x3a, 0x53, 0x98, 0xd7},
    .remote = {0x80, 0xba, 0xa3, 0x28, 0x97, 0xad},
};

static void write_local_name(const uint8_t *name)
{
    uint16_t length = strlen((const char *)name) + 1;
    BR23_ASSERT(length <= sizeof classic_device.name);
    memcpy(classic_device.name, name, length);
}

static void read_local_name(uint16_t opcode)
{
    enum { NAME_LENGTH = 248 };
    char *name = malloc(NAME_LENGTH);
    BR23_ASSERT(name);
    memset(name, 0, NAME_LENGTH);
    memcpy(name, classic_device.name, strlen(classic_device.name));
    hci_command_complete(opcode, local_name_fields, 0, name);
    free(name);
}

static void write_inquiry_response(const uint8_t *fields)
{
    enum { CAPACITY = 128, DM1_DATA = 16 };
    uint8_t length = 0;
    uint8_t offset = 0;
    while (fields[offset]) {
        unsigned size = fields[offset] + 1;
        length += size;
        offset += size;
    }
    BR23_ASSERT(length <= CAPACITY);

    InquiryResponse *response = &classic_device.response;
    response->length = length;
    if (length <= DM1_DATA)
        response->packet_type = PACKET_DM1;
    else
        response->packet_type = PACKET_DM3;
    if (!response->data)
        response->data = malloc(CAPACITY);
    BR23_ASSERT(response->data);
    /* The controller clears just the first word on reuse. */
    memset(response->data, 0, sizeof(uint32_t));
    memcpy(response->data, fields, response->length);
}

static void host_buffer_size(const uint8_t *parameters)
{
    HostBufferSize *host = &hci_info.host;
    uint16_t acl = bt_read16(parameters, 0);
    host->acl_size[0] = acl;
    host->acl_size[1] = acl >> 8;
    uint8_t sco = parameters[2];
    host->sco_size[1] = 0;
    host->sco_size[0] = sco;
    uint16_t acl_packets = bt_read16(parameters, 3);
    host->acl_packets[0] = acl_packets;
    host->acl_packets[1] = acl_packets >> 8;
    uint16_t sco_packets = bt_read16(parameters, 5);
    host->sco_packets[0] = sco_packets;
    host->sco_packets[1] = sco_packets >> 8;
}

static bool write_setting(uint16_t opcode, const uint8_t *parameters)
{
    switch (opcode) {
        case HCI_WRITE_PIN_TYPE:
            classic_device.pin_type = parameters[0];
            break;
        case HCI_WRITE_ACCEPT_TIMEOUT:
            classic_device.accept_timeout = bt_read16(parameters, 0);
            break;
        case HCI_WRITE_PAGE_TIMEOUT:
            classic_device.page_timeout = bt_read16(parameters, 0);
            break;
        case HCI_WRITE_PAGE_SCAN_ACTIVITY:
            classic_device.page_interval = bt_read16(parameters, 0);
            classic_device.page_window = bt_read16(parameters, 2);
            break;
        case HCI_WRITE_INQUIRY_SCAN_ACTIVITY:
            classic_device.inquiry_interval = bt_read16(parameters, 0);
            classic_device.inquiry_window = bt_read16(parameters, 2);
            break;
        case HCI_WRITE_AUTHENTICATION:
            classic_device.authentication = parameters[0];
            break;
        case HCI_WRITE_DEVICE_CLASS:
            classic_device.device_class = bt_read24(parameters, 0);
            break;
        case HCI_WRITE_VOICE_SETTING:
            classic_device.voice = bt_read16(parameters, 0);
            break;
        case HCI_WRITE_INQUIRY_SCAN_TYPE:
            classic_device.inquiry_scan_type = parameters[0];
            break;
        case HCI_WRITE_INQUIRY_MODE:
            classic_device.inquiry_mode = parameters[0];
            break;
        case HCI_WRITE_PAGE_SCAN_TYPE:
            classic_device.page_scan_type = parameters[0];
            break;
        case HCI_WRITE_SIMPLE_PAIRING:
            if (parameters[0])
                hci_info.features[1][0] |= HOST_SIMPLE_PAIRING;
            else
                hci_info.features[1][0] &= ~HOST_SIMPLE_PAIRING;
            break;
        default:
            return false;
    }
    hci_command_complete(opcode, opcode_only, 0);
    return true;
}

static bool read_setting(uint16_t opcode, const uint8_t *parameters)
{
    switch (opcode) {
        case HCI_READ_PIN_TYPE:
            hci_command_complete(opcode, "11", 0, classic_device.pin_type);
            return true;
        case HCI_READ_ACCEPT_TIMEOUT:
            /* This read also stores the two parameter bytes. */
            classic_device.accept_timeout = bt_read16(parameters, 0);
            hci_command_complete(opcode, "12", 0, classic_device.accept_timeout);
            return true;
        case HCI_READ_PAGE_SCAN_ACTIVITY:
            hci_command_complete(opcode, "122", 0, classic_device.page_interval,
                                 classic_device.page_window);
            return true;
        case HCI_READ_INQUIRY_SCAN_ACTIVITY:
            hci_command_complete(opcode, "122", 0, classic_device.inquiry_interval,
                                 classic_device.inquiry_window);
            return true;
        case HCI_READ_AUTHENTICATION:
            hci_command_complete(opcode, "11", 0, classic_device.authentication);
            return true;
        case HCI_READ_DEVICE_CLASS:
            hci_command_complete(opcode, "13", 0, classic_device.device_class);
            return true;
        case HCI_READ_VOICE_SETTING:
            hci_command_complete(opcode, "11", 0, classic_device.voice);
            return true;
        case HCI_READ_IAC_COUNT:
            hci_command_complete(opcode, "11", 0, classic_device.supported_iac);
            return true;
        case HCI_READ_CURRENT_IAC:
            /* The encoder receives the IAC address as its three-byte scalar. */
            hci_command_complete(opcode, "113", 0, classic_device.current_iac,
                                 (uintptr_t)classic_device.iac);
            return true;
        case HCI_READ_PAGE_SCAN_TYPE:
            /* The format has no place for the type, so the reply lacks it. */
            hci_command_complete(opcode, opcode_only, 0, classic_device.page_scan_type);
            return true;
        case HCI_READ_SIMPLE_PAIRING:
            hci_command_complete(opcode, "11", 0, hci_info.features[1][0] & HOST_SIMPLE_PAIRING);
            return true;
        default:
            return false;
    }
}

/* The commands of one link. The reply repeats the handle. */
static bool link_setting(uint16_t opcode, const uint8_t *parameters)
{
    enum { TRANSMIT_POWER_DBM = 8 };
    switch (opcode) {
        case HCI_READ_FLUSH_TIMEOUT:
            /* The encoder's "1H" layout ignores the flush timeout argument. */
            hci_command_complete(opcode, "1H", 0, bt_read16(parameters, 0), 0);
            return true;
        case HCI_WRITE_FLUSH_TIMEOUT:
        case HCI_WRITE_SUPERVISION_TIMEOUT:
            hci_command_complete(opcode, "1H", 0, bt_read16(parameters, 0));
            return true;
        case HCI_READ_TRANSMIT_POWER:
            hci_command_complete(opcode, "1H1", 0, bt_read16(parameters, 0), TRANSMIT_POWER_DBM);
            return true;
        case HCI_READ_SUPERVISION_TIMEOUT: {
            /* BR23 passes a double to an integer "1H2" descriptor. The
             * encoder consumes just the low word, so the timeout on the
             * wire is zero. Supply both PI32v2 argument words explicitly. */
            _Static_assert(sizeof(double) == 2 * sizeof(unsigned), "PI32v2 HCI timeout");
            const union {
                double slots;
                unsigned words[2];
            } timeout = {.slots = 32000.0};
            hci_command_complete(opcode, "1H2", 0, bt_read16(parameters, 0), timeout.words[0],
                                 timeout.words[1]);
            return true;
        }
        default:
            return false;
    }
}

int classic_baseband_command(uint16_t opcode, uint8_t *parameters)
{
    if (write_setting(opcode, parameters) || read_setting(opcode, parameters) ||
        link_setting(opcode, parameters))
        return 1;

    switch (opcode) {
        /* Accepted without an effect. */
        case HCI_SET_EVENT_FILTER:
        case HCI_WRITE_STORED_KEY:
        case HCI_WRITE_CURRENT_IAC:
        case HCI_SET_CHANNEL_CLASSIFICATION:
        case HCI_WRITE_LE_HOST_SUPPORT:
            break;
        case HCI_READ_STORED_KEY:
            hci_command_complete(opcode, "122", 0, 0, 0);
            return 1;
        case HCI_DELETE_STORED_KEY:
            hci_command_complete(opcode, "12", 0, 0);
            return 1;
        case HCI_WRITE_LOCAL_NAME:
            write_local_name(parameters);
            break;
        case HCI_READ_LOCAL_NAME:
            read_local_name(opcode);
            return 1;
        case HCI_WRITE_SCAN_ENABLE:
            hci_command_complete(opcode, opcode_only, 0);
            lmp_scan_enable(parameters[0]);
            return 1;
        case HCI_READ_SYNC_FLOW_CONTROL:
            HCI_LMP_INFO("Read synchronous flow control");
            return 1;
        case HCI_WRITE_SYNC_FLOW_CONTROL:
            HCI_LMP_INFO("Write synchronous flow control %d", parameters[0]);
            return 1;
        case HCI_SET_HOST_FLOW_CONTROL:
            HCI_LMP_INFO("Controller-to-host flow control %d", parameters[0]);
            return 1;
        case HCI_HOST_BUFFER_SIZE:
            host_buffer_size(parameters);
            break;
        case HCI_WRITE_INQUIRY_RESPONSE:
            write_inquiry_response(parameters + 1);
            break;
        case HCI_READ_INQUIRY_POWER:
            hci_command_complete(opcode, "11", 0, 0);
            return 1;
        default:
            return 0;
    }
    hci_command_complete(opcode, opcode_only, 0);
    return 1;
}
