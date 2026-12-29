#include "sdk/btstack/attributes.h"
#include "base/state.h"
#include "sdk/btstack/acl_reply.h"
#include "include_lib/btstack/att.h"
#include "include_lib/btstack/att_packet.h"
#include "include_lib/btstack/gatt.h"
#include "include_lib/btstack/gatt_database.h"
#include "sdk/btstack/host_state.h"
#include "sdk/btstack/le_session.h"
#include "include_lib/btstack/product.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "system/bluetooth_events.h"
#include "system/connection.h"
#include "system/peers.h"
#include <string.h>

/* Nothing reads it. The comparison with the factory image watches it. */
MODULE_STATE volatile uint8_t touch_report_read;

_Static_assert(READ_PAYLOAD < sizeof touch_report && ATT_VALUE + READ_PAYLOAD < ATT_READ_CAPACITY,
               "Report prefix");
_Static_assert(ATT_VALUE + sizeof le_session.advertisement.text < ATT_READ_CAPACITY, "Full name");

/* The host refreshes this reply from Main on every read. */
typedef struct {
    uint8_t header[ATT_VALUE];
    char text[ATT_VERSION_LENGTH];
} VersionReply;

_Static_assert(sizeof(VersionReply) == 17 && offsetof(VersionReply, text) == 10,
               "GATT firmware revision");
MODULE_STATE VersionReply firmware_revision = {{ATT_PACKET(8), ATT_READ_REPLY}, "0.0.0.0"};

static void read_version(AclPrimary *reply)
{
    uint16_t version = main_version();
    char *text = reply->scratch->version;
    text[0] = '0' | (version >> 12);
    text[1] = '.';
    text[2] = '0' | ((version >> 8) & 15);
    text[3] = '.';
    text[4] = '0' | ((version >> 4) & 15);
    text[5] = '.';
    text[6] = '0' | (version & 15);
    memcpy(firmware_revision.text, text, sizeof reply->scratch->version);

    /* What goes out is the size in the header of the reply. */
    const uint8_t *source = (const uint8_t *)&firmware_revision;
    uint16_t size = (uint8_t)(firmware_revision.header[ACL_SIZE] + L2CAP_SIZE) |
                    (firmware_revision.header[ACL_SIZE + 1] << 8);
    uint8_t *buffer = *reply->main;
    for (unsigned i = 0; i < sizeof firmware_revision; i++)
        buffer[i] = source[i];
    att_set_bearer(buffer, att_live_bearer());
    hci_send_acl(buffer + H4_HANDLE, size - H4_HANDLE);
}

static void read_name(void)
{
    connection_set_wireless_ready(1);
    connection_set_peer(1);
    /* This can switch tasks, so the name and the bearer are read after it. */
    task_post(bt_main_name, BT_LE_CONNECTED, 0, NULL);
    uint8_t length = le_session.advertisement.length - 1;
    const uint8_t *name = (const uint8_t *)le_session.advertisement.text;
    att_send_value(ATT_READ_REPLY, name, length, att_live_bearer());
}

/* The attribute at this handle returns the label of the image service with the
 * battery level in place of its first letter. */
static void read_battery(const AttBearer *bearer, uint8_t *buffer)
{
    enum { PERCENT_FULL = 100 };
    uint8_t reply[sizeof image_block_name];
    memcpy(reply, image_block_name, sizeof reply);
    reply[ATT_VALUE] = le_session.enabled ? PERCENT_FULL : 0;
    att_send_reply(buffer, reply, sizeof reply, *bearer);
}

typedef struct {
    uint8_t handle, size;
    const uint8_t *reply;
} FixedValue;

#define FIXED(handle, reply) {handle, sizeof(reply), (reply)}
static const FixedValue fixed_values[] = {
    FIXED(5, gamepad_appearance), FIXED(7, preferred_parameters), FIXED(11, manufacturer_name),
    FIXED(15, pnp_value),         FIXED(19, hid_information),     FIXED(20, empty_report),
    FIXED(25, touch_input_id),    FIXED(29, touch_output_id),     FIXED(30, first_contact),
    FIXED(31, word_reply),        FIXED(34, second_contact),      FIXED(35, word_reply),
    FIXED(38, third_contact),     FIXED(40, third_report_id),     FIXED(45, image_identity_name),
};

static void read_hid_value(unsigned handle, const AttBearer *bearer, AclPrimary *reply)
{
    enum { NAME = 3, REVISION = 14, REPORT_MAP_COPY = 28, BATTERY_VALUE = 49 };
    for (unsigned i = 0; i < sizeof fixed_values / sizeof *fixed_values; ++i) {
        const FixedValue *value = &fixed_values[i];
        if (value->handle == handle) {
            att_send_reply(*reply->main, value->reply, value->size, *bearer);
            return;
        }
    }
    switch (handle) {
        case NAME:
            read_name();
            break;
        case REVISION:
            read_version(reply);
            break;
        case REPORT_MAP_HANDLE:
        case REPORT_MAP_COPY:
            att_send_value(ATT_READ_REPLY, touch_report, READ_PAYLOAD, *bearer);
            break;
        case 39:
            att_read_word(1);
            break;
        case 44:
        case 48:
            att_read_word(0);
            break;
        case BATTERY_VALUE:
            read_battery(bearer, *reply->main);
            break;
        default:
            att_read_zero();
            break;
    }
}

void att_read(unsigned handle, const AttBearer *bearer, AclPrimary *reply)
{
    if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
        att_read_zero();
        le_session.subscribed = 1;
        connection_set_peer(1);
    } else if (peers_state()->flashplay.pair == LE_HID_PROFILE) {
        read_hid_value(handle, bearer, reply);
    }
}

void att_read_blob(uint16_t handle)
{
    if (handle != REPORT_MAP_HANDLE)
        return;
    touch_report_read = 1;
    unsigned offset = le_session.request.end;
    if (offset > sizeof touch_report) {
        enum { INVALID_OFFSET = 7 };
        att_error(handle, ATT_READ_BLOB, INVALID_OFFSET);
        return;
    }
    unsigned remaining = sizeof touch_report - offset;

    const uint8_t *value = touch_report + offset;
    if (remaining > READ_PAYLOAD) {
        att_blob(value, READ_PAYLOAD);
    } else {
        att_blob(value, remaining);
        host_state.control = 1;
    }
}
