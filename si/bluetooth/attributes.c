#include "bluetooth/att_packet.h"
#include "bluetooth/acl_reply.h"
#include "reconstruction/catalog.h"
#include "reconstruction/startup.h"
#include "base/hid_items.h"
#include "link/bluetooth.h"
#include "reconstruction/ram.h"
#include "system/message.h"
#include "system/task_config.h"
#include <string.h>

enum { READ_PAYLOAD = 22, REPORT_MAP_HANDLE = 21 };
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
const uint8_t touch_report[] = {
    PAGE(DIGITIZERS), USAGE(TOUCH_SCREEN), COLLECTION(APPLICATION),
    USAGE(FINGER), COLLECTION(2), CONTACT_FLAGS, POSITION, INPUT(VARIABLE), END_COLLECTION,
    COLLECTION(2), PAGE(DIGITIZERS), CONTACT_FLAGS, POSITION, INPUT(VARIABLE), END_COLLECTION,
    COLLECTION(2), PAGE(DIGITIZERS), CONTACT_FLAGS, POSITION, 0x46, 0, 0, INPUT(VARIABLE), END_COLLECTION,
    PAGE(DIGITIZERS), USAGE(CONTACT_COUNT), 0x95, 1, 0x75, 8, LOGICAL(0, 8), INPUT(VARIABLE),
    USAGE(CONTACT_LIMIT), 0xb1, VARIABLE, END_COLLECTION
};
_Static_assert(sizeof touch_report == 196, "Flashplay touch report map");

ATT_REPLY(touch_input_id, ATT_READ_REPLY, 0, 1);
ATT_REPLY(touch_output_id, ATT_READ_REPLY, 1, 2);
ATT_REPLY(gamepad_appearance, ATT_READ_REPLY, WORD(0x03c3));
ATT_REPLY(hid_information, ATT_READ_REPLY, WORD(0x111), 0, 2);
ATT_REPLY(pnp_value, ATT_READ_REPLY, 1, WORD(0x1949), WORD(0x0402), WORD(0));
ATT_REPLY(first_contact, ATT_READ_REPLY, 0, 0, 0, 0, 0, 0, 0, 0);
ATT_REPLY(second_contact, ATT_READ_REPLY, 0, 0, 0, 1, 0, 0, 0, 0);
ATT_REPLY(third_contact, ATT_READ_REPLY, 0, 0, 0, 2, 0, 0, 0, 0);
ATT_REPLY(preferred_parameters, ATT_READ_REPLY, WORD(12), WORD(12), WORD(0), WORD(200));
ATT_REPLY(image_block_name, ATT_READ_REPLY, 'I','m','g',' ','B','l','o','c','k',0);
ATT_REPLY(image_identity_name, ATT_READ_REPLY, 'I','m','g',' ','I','d','e','n','t','i','f','y',0);
ATT_REPLY(manufacturer_name, ATT_READ_REPLY, 'g','h','i','c','b','l','e','-','0','0','0','0','0','0');
ATT_REPLY(empty_report, ATT_READ_REPLY, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
// clang-format on

_Static_assert(READ_PAYLOAD < sizeof touch_report && ATT_VALUE + READ_PAYLOAD < ATT_READ_CAPACITY,
               "Report prefix and spare octet");
_Static_assert(offsetof(Controller, advertisement.text) + sizeof controller.advertisement.text ==
                       offsetof(Controller, before_reports) &&
                   ATT_VALUE + sizeof controller.advertisement.text < ATT_READ_CAPACITY,
               "Full name and spare octet");

VersionReply firmware_revision = {{ATT_PACKET(8), ATT_READ_REPLY}, "0.0.0.0"};
_Static_assert(sizeof(VersionReply) == 17 && offsetof(VersionReply, text) == 10,
               "GATT firmware revision");

static AttBearer current_bearer(void)
{
    const uint8_t *handle = (const uint8_t *)&controller.le_handle.value;
    const uint8_t *channel = (const uint8_t *)&controller.att_channel;
    return (AttBearer){{handle[0], handle[1]}, {channel[0], channel[1]}};
}

static void read_value(uint8_t reply[ATT_READ_CAPACITY], const uint8_t *value, uint8_t length,
                       AttBearer bearer)
{
    att_set_bearer(reply, bearer);
    reply[ACL_SIZE] = length + 5;
    reply[ACL_SIZE + 1] = (length + 5) >> 8;
    reply[L2CAP_SIZE] = length + 1;
    reply[L2CAP_SIZE + 1] = (length + 1) >> 8;
    reply[ATT_OPCODE] = ATT_READ_REPLY;
    for (unsigned i = 0; i < length + 1u; ++i)
        reply[ATT_VALUE + i] = value[i];
    hci_send_acl(reply + 1, length + 9);
}

static void read_version(AclReplies *reply)
{
    uint16_t version = startup.runtime.main_version;
    char text[sizeof firmware_revision.text] = "0.0.0.0";
    for (unsigned i = 0; i < 4; i++) {
        text[2 * i] = '0' | (version >> 12);
        version <<= 4;
    }
    /* Publish all seven bytes, including the separators, before sampling
     * the connection and channel again for the response. */
    memcpy(startup.version.text, text, sizeof text);
    /* The complete template is copied even though its writable ACL
     * header supplies the transmitted length. */
    uint16_t size = (uint8_t)(startup.version.header[ACL_SIZE] + 5) |
                    (startup.version.header[ACL_SIZE + 1] << 8);
    ATT_LOAD_REPLY(reply->standard, startup.version, current_bearer());
    hci_send_acl(reply->standard + 1, size - 1);
}

static void read_name(AclReplies *reply)
{
    controller.wireless_ready = 1;
    controller.peer_state = 1;
    task_post(catalog.bt_main_name, BT_LE_CONNECTED, 0, NULL);
    /* Posting can switch tasks. Use the live bearer and local name.
     * With a full 19-byte name the extra octet is the next byte of RAM. */
    uint8_t length = controller.advertisement.length - 1;
    const uint8_t *name = (const uint8_t *)&controller + offsetof(Controller, advertisement.text);
    read_value(reply->value, name, length, current_bearer());
}

void att_read(unsigned handle, AttBearer bearer, AclReplies *reply)
{
    if (controller.flashplay.pair == LE_SERIAL_PROFILE) {
        att_read_zero();
        controller.le_subscribed = 1;
        controller.peer_state = 1;
        return;
    }
    if (controller.flashplay.pair != LE_HID_PROFILE)
        return;
    /* Short replies with no intervening callback use the fields captured
     * from this request, even if another packet has since arrived. */
    switch (handle) {
        case 3:
            read_name(reply);
            break;
        case 5:
            ATT_SEND_REPLY(reply->standard, catalog.gamepad_appearance, bearer);
            break;
        case 7:
            ATT_SEND_REPLY(reply->standard, catalog.preferred_parameters, bearer);
            break;
        case 11:
            ATT_SEND_REPLY(reply->standard, catalog.manufacturer_name, bearer);
            break;
        case 14:
            read_version(reply);
            break;
        case 15:
            ATT_SEND_REPLY(reply->standard, catalog.pnp_value, bearer);
            break;
        case 19:
            ATT_SEND_REPLY(reply->standard, catalog.hid_information, bearer);
            break;
        case 20:
            ATT_SEND_REPLY(reply->standard, catalog.empty_report, bearer);
            break;
        case REPORT_MAP_HANDLE:
        case 28:
            read_value(reply->value, catalog.reports.touch_report, READ_PAYLOAD, bearer);
            break;
        case 25:
            ATT_SEND_REPLY(reply->standard, catalog.touch_input_id, bearer);
            break;
        case 29:
            ATT_SEND_REPLY(reply->standard, catalog.touch_output_id, bearer);
            break;
        case 30:
            ATT_SEND_REPLY(reply->standard, catalog.first_contact, bearer);
            break;
        case 31:
        case 35:
            ATT_SEND_REPLY(reply->standard, catalog.word_reply, bearer);
            break;
        case 34:
            ATT_SEND_REPLY(reply->standard, catalog.second_contact, bearer);
            break;
        case 38:
            ATT_SEND_REPLY(reply->standard, catalog.third_contact, bearer);
            break;
        case 39:
            att_read_word(1);
            break;
        case 40:
            ATT_LOAD_REPLY(reply->standard, catalog.touch_output_id, bearer);
            reply->standard[ATT_VALUE] = 4;
            hci_send_acl(reply->standard + 1, sizeof catalog.touch_output_id - 1);
            break;
        case 44:
        case 48:
            att_read_word(0);
            break;
        case 45:
            ATT_SEND_REPLY(reply->standard, catalog.image_identity_name, bearer);
            break;
        case 49:
            ATT_LOAD_REPLY(reply->standard, catalog.image_block_name, bearer);
            /* This handle returns the battery value in the first byte
             * of an image block label and retains the rest of the label. */
            reply->standard[ATT_VALUE] = controller.host_enabled ? 100 : 0;
            hci_send_acl(reply->standard + 1, sizeof catalog.image_block_name - 1);
            break;
        default:
            att_read_zero();
            break;
    }
}

void att_read_blob(uint16_t handle)
{
    if (handle != REPORT_MAP_HANDLE)
        return;
    controller.touch_report_read = 1;
    unsigned offset = controller.le_request.end;
    unsigned remaining = sizeof touch_report - offset;

    /* The response builder copies one more byte than it sends. Use the
     * enclosing catalog so the last fragment can read the first byte of
     * the following Switch descriptor within the same object. */
    const uint8_t *reports = (const uint8_t *)&catalog.reports;
    const uint8_t *value = reports + offsetof(ReportCatalog, touch_report) + offset;
    if (remaining > READ_PAYLOAD)
        att_blob(value, READ_PAYLOAD);
    else {
        att_blob(value, remaining);
        controller.control_state = 1;
    }
}
