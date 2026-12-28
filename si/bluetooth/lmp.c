#include "bluetooth/lmp.h"
#include "bluetooth/bulk.h"
#include "bluetooth/bulk_pool.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_handle.h"
#include "bluetooth/lmp_opcode.h"
#include "kernel/fault.h"
#include "kernel/task.h"
#include <string.h>

enum { DETACH = 7, SETUP_COMPLETE = 49, ESCAPE_4 = 127 };
enum { SETUP_SENT = 1 << 2 };

LmpConnection connections[BR_EDR_LINKS];

void lmp_reset_connections(void)
{
    for (LmpConnection *link = connections; link < connections + BR_EDR_LINKS; ++link)
        memset(link, 0, sizeof *link);
}

void lmp_detach(LmpConnection *connection, uint8_t reason)
{
    if (!connection->link || connection->state & DETACH_SENT)
        return;
    connection->state |= DETACH_SENT;
    connection->error = reason;
    lmp_request(connection, "11", DETACH << 1, reason);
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

const char feature_fields[] = "1C008";
const char extended_fields[] = "b04C008";

void lmp_request_features(LmpConnection *connection)
{
    lmp_request(connection, feature_fields, LMP_FEATURES_REQUEST, hci_info.features[0]);
}

void lmp_request_version(LmpConnection *connection)
{
    enum { VERSION_REQ = 37 };
    lmp_request(connection, "1122", VERSION_REQ << 1, hci_info.lmp_version, hci_info.manufacturer,
                hci_info.lmp_subversion);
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

enum { FIRST_SYNC_HANDLE = 1, LAST_SYNC_HANDLE = 11 };

static uint8_t last_sync_handle = FIRST_SYNC_HANDLE;

void lmp_dump(void)
{
    buffer_inspect(rx_pool());
}

void *lmp_malloc(unsigned size)
{
    void *data = buffer_alloc(rx_pool(), size);
    if (!data) {
        lmp_dump();
        return NULL;
    }
    memset(data, 0, size);
    return data;
}

EscoConnection *lmp_esco_open(LmpConnection *connection)
{
    if (!connection->esco) {
        connection->esco = lmp_malloc(sizeof *connection->esco);
        if (connection->esco) {
            /* The controller clears the record again after publishing it. */
            memset(connection->esco, 0, sizeof *connection->esco);
            connection->esco->owner = connection;
            if (last_sync_handle >= LAST_SYNC_HANDLE)
                last_sync_handle = FIRST_SYNC_HANDLE;
            else
                ++last_sync_handle;
            connection->esco->handle = last_sync_handle;
            return connection->esco;
        }
    }
    cpu_assert_debug();
    for (;;) {
    }
}

uint8_t lmp_has_esco(void)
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

enum { LMP_PAYLOAD = 17 };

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
