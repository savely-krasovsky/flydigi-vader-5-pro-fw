#include "bluetooth/gatt.h"
#include "bluetooth/acl_reply.h"
#include "reconstruction/catalog.h"
#include "reconstruction/startup.h"
#include "link/bluetooth.h"
#include "reconstruction/ram.h"
#include "system/message.h"
#include "system/task_config.h"
#include <string.h>

_Static_assert(READ_PAYLOAD < sizeof catalog.reports.touch_report &&
                   ATT_VALUE + READ_PAYLOAD < ATT_READ_CAPACITY,
               "Report prefix and spare octet");
_Static_assert(offsetof(Controller, advertisement.text) + sizeof controller.advertisement.text ==
                       offsetof(Controller, before_reports) &&
                   ATT_VALUE + sizeof controller.advertisement.text < ATT_READ_CAPACITY,
               "Full name and spare octet");

static inline __attribute__((always_inline)) AttBearer current_bearer(void)
{
    const uint8_t *handle = (const uint8_t *)&controller.le_handle.value;
    const uint8_t *channel = (const uint8_t *)&controller.att_channel;
    return (AttBearer){{handle[0], handle[1]}, {channel[0], channel[1]}};
}

static inline __attribute__((always_inline)) void
read_value(uint8_t reply[ATT_READ_CAPACITY], const uint8_t *value, uint8_t length, AttBearer bearer)
{
    att_set_bearer(reply, bearer);
    reply[ACL_SIZE] = length + 5;
    reply[ACL_SIZE + 1] = (length + 5) >> 8;
    reply[L2CAP_SIZE] = length + 1;
    reply[L2CAP_SIZE + 1] = (length + 1) >> 8;
    reply[ATT_OPCODE] = ATT_READ_REPLY;
    for (uint8_t i = 0; i < length + 1u; ++i)
        reply[ATT_VALUE + i] = value[i];
    hci_send_acl(reply + 1, length + 9);
}

static void read_version(AclPrimary *reply)
{
    uint16_t version = startup.runtime.main_version;
    char *text = reply->scratch->version;
    text[0] = '0' | (version >> 12);
    text[1] = '.';
    text[2] = '0' | ((version >> 8) & 15);
    text[3] = '.';
    text[4] = '0' | ((version >> 4) & 15);
    text[5] = '.';
    text[6] = '0' | (version & 15);
    /* Publish all seven bytes, including the separators, before sampling
     * the connection and channel again for the response. */
    memcpy(startup.version.text, text, sizeof reply->scratch->version);
    /* The complete template is copied even though its writable ACL
     * header supplies the transmitted length. */
    uint16_t size = (uint8_t)(startup.version.header[ACL_SIZE] + 5) |
                    (startup.version.header[ACL_SIZE + 1] << 8);
    ATT_LOAD_REPLY((*reply->main), startup.version, current_bearer());
    hci_send_acl((*reply->main) + 1, size - 1);
}

static void read_name(uint8_t *value)
{
    controller.wireless_ready = 1;
    controller.peer_state = 1;
    task_post(catalog.bt_main_name, BT_LE_CONNECTED, 0, NULL);
    /* Posting can switch tasks. Use the live bearer and local name.
     * With a full 19-byte name the extra octet is the next byte of RAM. */
    uint8_t length = controller.advertisement.length - 1;
    const uint8_t *name = (const uint8_t *)&controller + offsetof(Controller, advertisement.text);
    read_value(value, name, length, current_bearer());
}

void att_read(unsigned handle, const AttBearer *bearer, AclPrimary *reply)
{
    if (__builtin_expect(controller.flashplay.pair == LE_SERIAL_PROFILE, 0)) {
        att_read_zero();
        controller.le_subscribed = 1;
        controller.peer_state = 1;
        return;
    }
    if (controller.flashplay.pair != LE_HID_PROFILE)
        return;
    /* Short replies with no intervening callback use the fields captured
     * from this request, even if another packet has since arrived. */
    uint8_t value[ATT_READ_CAPACITY];
    switch (handle) {
        case 3:
            read_name(value);
            break;
        case 5:
            ATT_SEND_REPLY((*reply->main), catalog.gamepad_appearance, *bearer);
            break;
        case 7:
            ATT_SEND_REPLY((*reply->main), catalog.preferred_parameters, *bearer);
            break;
        case 11:
            ATT_SEND_REPLY((*reply->main), catalog.manufacturer_name, *bearer);
            break;
        case 14:
            read_version(reply);
            break;
        case 15:
            ATT_SEND_REPLY((*reply->main), catalog.pnp_value, *bearer);
            break;
        case 19:
            ATT_SEND_REPLY((*reply->main), catalog.hid_information, *bearer);
            break;
        case 20:
            ATT_SEND_REPLY((*reply->main), catalog.empty_report, *bearer);
            break;
        case REPORT_MAP_HANDLE:
        case 28:
            read_value(value, catalog.reports.touch_report, READ_PAYLOAD, *bearer);
            break;
        case 25:
            ATT_SEND_REPLY((*reply->main), catalog.touch_input_id, *bearer);
            break;
        case 29:
            ATT_SEND_REPLY((*reply->main), catalog.touch_output_id, *bearer);
            break;
        case 30:
            ATT_SEND_REPLY((*reply->main), catalog.first_contact, *bearer);
            break;
        case 31:
        case 35:
            ATT_SEND_REPLY((*reply->main), catalog.word_reply, *bearer);
            break;
        case 34:
            ATT_SEND_REPLY((*reply->main), catalog.second_contact, *bearer);
            break;
        case 38:
            ATT_SEND_REPLY((*reply->main), catalog.third_contact, *bearer);
            break;
        case 39:
            att_read_word(1);
            break;
        case 40:
            ATT_LOAD_REPLY((*reply->main), catalog.touch_output_id, *bearer);
            (*reply->main)[ATT_VALUE] = 4;
            hci_send_acl((*reply->main) + 1, sizeof catalog.touch_output_id - 1);
            break;
        case 44:
        case 48:
            att_read_word(0);
            break;
        case 45:
            ATT_SEND_REPLY((*reply->main), catalog.image_identity_name, *bearer);
            break;
        case 49:
            ATT_LOAD_REPLY((*reply->main), catalog.image_block_name, *bearer);
            /* This handle returns the battery value in the first byte
             * of an image block label and retains the rest of the label. */
            (*reply->main)[ATT_VALUE] = controller.host_enabled ? 100 : 0;
            hci_send_acl((*reply->main) + 1, sizeof catalog.image_block_name - 1);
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
    unsigned remaining = sizeof catalog.reports.touch_report - offset;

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
