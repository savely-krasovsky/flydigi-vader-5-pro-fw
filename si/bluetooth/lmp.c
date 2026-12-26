#include "bluetooth/lmp.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/classic_radio.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/format.h"
#include "system/fault.h"
#include "system/task.h"
#include <string.h>

enum {
    LMP_POWER = 1 << 0,
    LMP_TEST = 1 << 1,
    LMP_UNSNIFF = 1 << 2,
    LMP_PAUSE = 1 << 3,
    LMP_AFH = 1 << 4,
    LMP_ENCRYPTION_CHANGE = 1 << 2,
    DM1 = 3,
    LMP_PAYLOAD = 17,
};

enum { DETACH = 7, SETUP_COMPLETE = 49, ESCAPE_4 = 127 };
enum { SETUP_SENT = 1 << 2 };

LmpConnection connections[BR_EDR_LINKS];

void lmp_reset_connections(void)
{
    for (LmpConnection *link = connections; link != connections + BR_EDR_LINKS; ++link)
        memset(link, 0, sizeof *link);
}

/* Prefix letters describe actions at the radio boundary. Remaining
 * fields describe the payload using the controller's HCI encoder. */
void lmp_format_packet(TransmitPacket *packet, const char *format, va_list args)
{
    for (;; ++format) {
        switch ((uint8_t)*format) {
            case 'e':
                packet->encryption_before = va_arg(args, int) | LMP_ENCRYPTION_CHANGE;
                break;
            case 'E':
                packet->encryption_after = va_arg(args, int) | LMP_ENCRYPTION_CHANGE;
                break;
            case 'v':
                packet->event_before = va_arg(args, int);
                break;
            case 'V':
                packet->event_after = va_arg(args, int);
                break;
            case 'M':
                packet->max_slots_after = va_arg(args, int);
                break;
            case 'P':
                packet->actions |= LMP_POWER;
                break;
            case 'D':
                packet->actions |= LMP_TEST;
                break;
            case 'S':
                packet->actions |= LMP_UNSNIFF;
                break;
            case 'G':
                packet->actions |= LMP_PAUSE;
                break;
            case 'A':
                packet->actions |= LMP_AFH;
                break;
            default:
                packet->llid = ACL_CONTROL;
                packet->packet_type = DM1;
                packet->length = packet_encode(packet->data, format, args);
                return;
        }
    }
}

static inline TransmitPacket *lmp_packet(void)
{
    TransmitPacket *packet = transmit_alloc(LMP_PAYLOAD);
    if (!packet) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return packet;
}

void lmp_request(LmpConnection *connection, const char *format, ...)
{
    TransmitPacket *packet = lmp_packet();
    va_list args;
    va_start(args, format);
    lmp_format_packet(packet, format, args);
    va_end(args);
    if (connection->role == 1)
        packet->data[0] |= 1;
    radio_enqueue(connection->link, packet);
}

void lmp_response(LmpConnection *connection, const char *format, ...)
{
    TransmitPacket *packet = lmp_packet();
    va_list args;
    va_start(args, format);
    lmp_format_packet(packet, format, args);
    va_end(args);
    packet->data[0] |= connection->transaction;
    radio_enqueue(connection->link, packet);
}

void lmp_detach(LmpConnection *connection, uint8_t reason)
{
    if (!connection->link || connection->state & DETACH_SENT)
        return;
    connection->state |= DETACH_SENT;
    connection->error = reason;
    lmp_request(connection, opcode_reason, DETACH << 1, reason);
    task_delay(20);
}

void lmp_setup_complete(LmpConnection *connection)
{
    if (connection->state & SETUP_SENT)
        return;
    connection->state |= SETUP_SENT;
    lmp_request(connection, opcode_only, SETUP_COMPLETE << 1);
}

LmpConnection *lmp_find(RadioLink *link)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->link == link)
            return c;
    return NULL;
}

bool lmp_has_esco(void)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->esco)
            return true;
    return false;
}

bool lmp_active_esco(void)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->handle && c->esco)
            return true;
    return false;
}

LmpConnection *lmp_by_handle(unsigned handle)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->handle && c->handle == handle)
            return c;
    return NULL;
}

LmpConnection *lmp_by_esco(unsigned handle)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->esco && c->esco->handle == handle)
            return c;
    return NULL;
}

void lmp_send_acl(const uint8_t *packet, unsigned size)
{
    enum { HEADER = 4, CONTINUATION = 0x10, ACL_SENT = 10 };
    LmpConnection *connection = lmp_by_handle(bt_read16(packet, 0) & HANDLE_MASK);
    if (!connection)
        return;
    unsigned length = size - HEADER;
    TransmitPacket *tx = transmit_alloc(length);
    memcpy(tx->data, packet + HEADER, length);
    tx->offset = 0;
    tx->length = length;
    tx->event_after = ACL_SENT;
    tx->llid = (packet[1] & 0xf0) == CONTINUATION ? ACL_CONTINUATION : ACL_START;
    radio_enqueue(connection->link, tx);
}

static const char feature_fields[] = "1C008";
static const char version_fields[] = "1122";
static const char extended_fields[] = "b04C008";

void lmp_process(LmpConnection *connection, ReceivePacket *packet, const LmpRequest *request)
{
    if (!connection->role_handler)
        return;
    while (connection->role_handler(connection, packet, request)) {
    }
}

void lmp_request_name(LmpConnection *connection)
{
    lmp_request(connection, opcode_reason, 2, 0);
}

void lmp_request_features(LmpConnection *connection)
{
    enum { FEATURES_REQ = 39 };
    lmp_request(connection, feature_fields, FEATURES_REQ << 1, hci_info.features[0]);
}

void lmp_request_version(LmpConnection *connection)
{
    enum { VERSION_REQ = 37 };
    lmp_request(connection, version_fields, VERSION_REQ << 1, hci_info.lmp_version,
                hci_info.manufacturer, hci_info.lmp_subversion);
}

void lmp_request_extended_features(LmpConnection *connection)
{
    enum { FEATURES_REQ_EXT = 3 };
    lmp_request(connection, extended_fields, ESCAPE_4 << 1, FEATURES_REQ_EXT, 1, 1,
                hci_info.features[1]);
}

void lmp_read_version(unsigned handle)
{
    lmp_request_version(lmp_by_handle(handle));
}

static const char remove_sco_fields[] = "b03";
static const char remove_esco_fields[] = "b04";

int classic_disconnect(unsigned handle, uint8_t reason)
{
    enum { DISCONNECT_COMMAND = 0x0406, LOCAL_HOST = 0x16, ESCO = 2 };
    enum { REMOVE_SCO = 44, REMOVE_ESCO = 13, WAIT_REMOVE_SCO = 83, WAIT_REMOVE_ESCO = 85 };

    if (lmp_by_handle(handle))
        return controller_link_command(handle, 2, DISCONNECT_COMMAND, reason);
    if (!handle)
        return 1;

    /* Synchronous links use a local termination reason independently of
     * the reason in the host command. The PDU carries the air handle. */
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c) {
        EscoConnection *audio = c->esco;
        if (!audio || audio->handle != handle)
            continue;
        if (audio->link_type == ESCO) {
            lmp_request(c, remove_esco_fields, ESCAPE_4 << 1, REMOVE_ESCO, audio->parameters.handle,
                        LOCAL_HOST);
            c->step = WAIT_REMOVE_ESCO;
        } else {
            lmp_request(c, remove_sco_fields, REMOVE_SCO << 1, audio->parameters.handle,
                        LOCAL_HOST);
            c->step = WAIT_REMOVE_SCO;
        }
    }
    return 0;
}

void classic_reset(void)
{
    unsigned active = 0;
    for (LmpConnection *item = connections; item != connections + BR_EDR_LINKS; ++item) {
        if (item->handle && !(item->link->link_flags & 4))
            ++active;
    }
    if (active) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    lmp_cancel_page();
    lmp_cancel_inquiry_scan();
    lmp_cancel_page_scan();
    activity_close_all();
    classic_cancel_supervision();
    bulk_start();
    classic_state_reset();
    lmp_reset_connections();
}

LmpConnection *lmp_by_address(const uint8_t *address)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c) {
        if (c->handle && c->link && (!address || !memcmp(c->link->address, address, 6)))
            return c;
    }
    return NULL;
}
