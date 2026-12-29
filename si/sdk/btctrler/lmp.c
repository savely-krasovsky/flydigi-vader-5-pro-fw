#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/bulk.h"
#include "sdk/btctrler/bulk_pool.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btctrler/format.h"
#include "sdk/btctrler/lmp_handle.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "kernel/fault.h"
#include "kernel/task.h"
#include <string.h>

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
    lmp_request(connection, "11", LMP_DETACH, reason);
    task_delay(LMP_DETACH_TICKS);
}

void lmp_setup_complete(LmpConnection *connection)
{
    if (connection->state & SETUP_SENT)
        return;
    connection->state |= SETUP_SENT;
    lmp_request(connection, opcode_only, LMP_SETUP_COMPLETE);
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
    lmp_request(connection, "1122", LMP_VERSION_REQUEST, hci_info.lmp_version,
                hci_info.manufacturer, hci_info.lmp_subversion);
}

void lmp_request_extended_features(LmpConnection *connection)
{
    lmp_request(connection, extended_fields, LMP_ESCAPE_EXTENDED, LMP_EXT_FEATURES_REQUEST, 1, 1,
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

/* The longest PDU: an opcode and a block of 16 bytes. */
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
