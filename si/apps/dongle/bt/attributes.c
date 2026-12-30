#include "btstack/gatt.h"
#include "btstack/host.h"
#include "bt/gatt_database.h"
#include "link/board.h"
#include "base/hid_items.h"
#include "base/state.h"
#include "bluetooth_events.h"
#include "system/connection.h"
#include "state/connection_policy.h"
#include "state/peers.h"
#include "system/os/os_api.h"
#include <string.h>

enum {
    DIGITIZERS = 13,
    TOUCH_SCREEN = 4,
    FINGER = 0x22,
    TIP = 0x42,
    IN_RANGE = 0x32,
    CONTACT_ID = 0x51,
    CONTACT_COUNT = 0x54,
    CONTACT_LIMIT = 0x55
};

#define CONTACT_FLAGS                                                                              \
    USAGE(TIP), LOGICAL(0, 1), BITS(1, 1), INPUT(VARIABLE), USAGE(IN_RANGE), INPUT(VARIABLE),      \
        0x75, 6, USAGE(CONTACT_ID), 0x95, 1, INPUT(VARIABLE)
#define POSITION                                                                                   \
    PAGE(DESKTOP), 0x16, 0, 0, 0x26, 0xff, 0x0f, 0x75, 16, 0x55, 0, 0x65, 0, USAGE(X),             \
        PHYSICAL_MAX(0), INPUT(VARIABLE), USAGE(Y)

// clang-format off
static const uint8_t touch_report[] = {
    PAGE(DIGITIZERS), USAGE(TOUCH_SCREEN), COLLECTION(APPLICATION),
    USAGE(FINGER), COLLECTION(2), CONTACT_FLAGS, POSITION, INPUT(VARIABLE), END_COLLECTION,
    COLLECTION(2), PAGE(DIGITIZERS), CONTACT_FLAGS, POSITION, INPUT(VARIABLE), END_COLLECTION,
    COLLECTION(2), PAGE(DIGITIZERS), CONTACT_FLAGS, POSITION, 0x46, 0, 0, INPUT(VARIABLE), END_COLLECTION,
    PAGE(DIGITIZERS), USAGE(CONTACT_COUNT), 0x95, 1, 0x75, 8, LOGICAL(0, 8), INPUT(VARIABLE),
    USAGE(CONTACT_LIMIT), 0xb1, VARIABLE, END_COLLECTION
};
_Static_assert(sizeof touch_report == 196, "Flashplay touch report map");

static ATT_REPLY(touch_input_id, ATT_READ_REPLY, 0, 1);
static ATT_REPLY(touch_output_id, ATT_READ_REPLY, 1, 2);
static ATT_REPLY(third_report_id, ATT_READ_REPLY, 4, 2);
static ATT_REPLY(gamepad_appearance, ATT_READ_REPLY, WORD(0x03c3));
static ATT_REPLY(hid_information, ATT_READ_REPLY, WORD(0x111), 0, 2);
static ATT_REPLY(pnp_value, ATT_READ_REPLY, 1, WORD(0x1949), WORD(0x0402), WORD(0));
static ATT_REPLY(first_contact, ATT_READ_REPLY, 0, 0, 0, 0, 0, 0, 0, 0);
static ATT_REPLY(second_contact, ATT_READ_REPLY, 0, 0, 0, 1, 0, 0, 0, 0);
static ATT_REPLY(third_contact, ATT_READ_REPLY, 0, 0, 0, 2, 0, 0, 0, 0);
static ATT_REPLY(preferred_parameters, ATT_READ_REPLY, WORD(12), WORD(12), WORD(0), WORD(200));
static ATT_REPLY(image_block_name, ATT_READ_REPLY, 'I','m','g',' ','B','l','o','c','k',0);
static ATT_REPLY(image_identity_name, ATT_READ_REPLY, 'I','m','g',' ','I','d','e','n','t','i','f','y',0);
static ATT_REPLY(manufacturer_name, ATT_READ_REPLY, 'g','h','i','c','b','l','e','-','0','0','0','0','0','0');
static ATT_REPLY(empty_report, ATT_READ_REPLY, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
// clang-format on

/* Nothing reads it. The comparison with the factory image watches it. */
MODULE_STATE volatile uint8_t touch_report_read;

_Static_assert(READ_PAYLOAD < sizeof touch_report && ATT_VALUE + READ_PAYLOAD < ATT_READ_CAPACITY,
               "Report prefix");
_Static_assert(ATT_VERSION_LENGTH <= ATT_TEXT_CAPACITY, "Firmware revision text");

/* The host refreshes this reply from Main on every read. */
typedef struct {
    uint8_t header[ATT_VALUE];
    char text[ATT_VERSION_LENGTH];
} VersionReply;

_Static_assert(sizeof(VersionReply) == 17 && offsetof(VersionReply, text) == 10,
               "GATT firmware revision");
MODULE_STATE VersionReply firmware_revision = {{ATT_PACKET(8), ATT_READ_REPLY}, "0.0.0.0"};

static void read_version(uint8_t *buffer, char *text)
{
    uint16_t version = main_version();
    text[0] = '0' | (version >> 12);
    text[1] = '.';
    text[2] = '0' | ((version >> 8) & 15);
    text[3] = '.';
    text[4] = '0' | ((version >> 4) & 15);
    text[5] = '.';
    text[6] = '0' | (version & 15);
    memcpy(firmware_revision.text, text, sizeof firmware_revision.text);

    /* What goes out is the size in the header of the reply. */
    const uint8_t *source = (const uint8_t *)&firmware_revision;
    uint16_t size = (uint8_t)(firmware_revision.header[ACL_SIZE] + L2CAP_SIZE) |
                    (firmware_revision.header[ACL_SIZE + 1] << 8);
    for (unsigned i = 0; i < sizeof firmware_revision; i++)
        buffer[i] = source[i];
    att_set_bearer(buffer, att_live_bearer());
    hci_send_acl(buffer + H4_HANDLE, size - H4_HANDLE);
}

static void read_name(void)
{
    policy_set_wireless_ready(1);
    connection_set_peer(1);
    /* This can switch tasks, so the name and the bearer are read after it. */
    os_taskq_post_type(bt_main_name, BT_LE_CONNECTED, 0, NULL);
    att_reply_name();
}

/* The attribute at this handle returns the label of the image service with the
 * battery level in place of its first letter. */
static void read_battery(AttBearer bearer, uint8_t *buffer)
{
    enum { PERCENT_FULL = 100 };
    uint8_t reply[sizeof image_block_name];
    memcpy(reply, image_block_name, sizeof reply);
    reply[ATT_VALUE] = att_server_enabled() ? PERCENT_FULL : 0;
    att_send_reply(buffer, reply, sizeof reply, bearer);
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

static void read_hid_value(unsigned handle, AttBearer bearer, uint8_t *buffer,
                           char text[ATT_TEXT_CAPACITY])
{
    enum { NAME = 3, REVISION = 14, REPORT_MAP_COPY = 28, BATTERY_VALUE = 49 };
    for (unsigned i = 0; i < sizeof fixed_values / sizeof *fixed_values; ++i) {
        const FixedValue *value = &fixed_values[i];
        if (value->handle == handle) {
            att_send_reply(buffer, value->reply, value->size, bearer);
            return;
        }
    }
    switch (handle) {
        case NAME:
            read_name();
            break;
        case REVISION:
            read_version(buffer, text);
            break;
        case REPORT_MAP_HANDLE:
        case REPORT_MAP_COPY:
            att_send_value(ATT_READ_REPLY, touch_report, READ_PAYLOAD, bearer);
            break;
        case 39:
            att_read_word(1);
            break;
        case 44:
        case 48:
            att_read_word(0);
            break;
        case BATTERY_VALUE:
            read_battery(bearer, buffer);
            break;
        default:
            att_read_zero();
            break;
    }
}

void gatt_read(uint16_t handle, AttBearer bearer, uint8_t *buffer, char text[ATT_TEXT_CAPACITY])
{
    if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
        att_read_zero();
        att_subscribe();
    } else if (peers_state()->flashplay.pair == LE_HID_PROFILE) {
        read_hid_value(handle, bearer, buffer, text);
    }
}

void gatt_read_blob(uint16_t handle, const LeRequest *range)
{
    if (handle != REPORT_MAP_HANDLE)
        return;
    touch_report_read = 1;
    unsigned offset = range->end;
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
        att_control_ready();
    }
}
