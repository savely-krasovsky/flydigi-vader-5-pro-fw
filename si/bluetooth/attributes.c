#include "bluetooth/att_packet.h"
#include "reconstruction/catalog.h"
#include "reconstruction/initial.h"
#include "base/hid_items.h"
#include "link/bluetooth.h"
#include "link/identity.h"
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
static const uint8_t touch_report[] = {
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

static VersionReply firmware_revision = {{ATT_PACKET(8), ATT_READ_REPLY}, "0.0.0.0"};
_Static_assert(sizeof(VersionReply) == 17 && offsetof(VersionReply, text) == 10,
               "GATT firmware revision");

static void read_version(void)
{
    uint16_t version = runtime.main_version;
    char text[sizeof firmware_revision.text] = "0.0.0.0";
    for (unsigned i = 0; i < 4; i++) {
        text[2 * i] = '0' | (version >> 12);
        version <<= 4;
    }
    /* Publish all seven bytes, including the separators, before sampling
     * the connection and channel again for the response. */
    memcpy(firmware_revision.text, text, sizeof text);
    att_send_template((const uint8_t *)&firmware_revision);
}

static void read_name(void)
{
    controller.wireless_ready = 1;
    controller.peer_state = 1;
    task_post(bt_main_name, BT_LE_CONNECTED, 0, NULL);
    /* Posting can switch tasks. Use the live bearer and local name.
     * With a full 19-byte name the extra octet is the next byte of RAM. */
    uint8_t length = controller.advertisement.length - 1;
    const uint8_t *name = (const uint8_t *)&controller + offsetof(Controller, advertisement.text);
    att_read_value(name, length, att_current_bearer());
}

void att_read(unsigned handle, AttBearer bearer)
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
            read_name();
            break;
        case 5:
            att_send_packet(gamepad_appearance, bearer);
            break;
        case 7:
            att_send_packet(preferred_parameters, bearer);
            break;
        case 11:
            att_send_packet(manufacturer_name, bearer);
            break;
        case 14:
            read_version();
            break;
        case 15:
            att_send_packet(pnp_value, bearer);
            break;
        case 19:
            att_send_packet(hid_information, bearer);
            break;
        case 20:
            att_send_packet(empty_report, bearer);
            break;
        case REPORT_MAP_HANDLE:
        case 28:
            att_read_value(touch_report, READ_PAYLOAD, bearer);
            break;
        case 25:
            att_send_packet(touch_input_id, bearer);
            break;
        case 29:
            att_send_packet(touch_output_id, bearer);
            break;
        case 30:
            att_send_packet(first_contact, bearer);
            break;
        case 31:
        case 35:
            att_send_packet(catalog.word_reply, bearer);
            break;
        case 34:
            att_send_packet(second_contact, bearer);
            break;
        case 38:
            att_send_packet(third_contact, bearer);
            break;
        case 39:
            att_read_word(1);
            break;
        case 40: {
            uint8_t id[sizeof touch_output_id];
            memcpy(id, touch_output_id, sizeof id);
            id[ATT_VALUE] = 4;
            att_send_packet(id, bearer);
            break;
        }
        case 44:
        case 48:
            att_read_word(0);
            break;
        case 45:
            att_send_packet(image_identity_name, bearer);
            break;
        case 49: {
            uint8_t reply[sizeof image_block_name];
            memcpy(reply, image_block_name, sizeof reply);
            /* This handle returns the battery value in the first byte
             * of an image block label and retains the rest of the label. */
            reply[ATT_VALUE] = controller.host_enabled ? 100 : 0;
            att_send_packet(reply, bearer);
            break;
        }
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
