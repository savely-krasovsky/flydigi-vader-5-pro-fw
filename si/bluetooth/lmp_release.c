#include "bluetooth/lmp_release.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/sniff.h"
#include "bluetooth/transport.h"
#include "system/fault.h"
#include "system/heap.h"
#include "system/task.h"
#include "system/task_timer.h"
#include <stdlib.h>
#include <string.h>

enum {
    CONNECTING = 1,
    CONNECTED = 2,
    SILENT_DETACH = 1 << 21,
    CONNECTION_COMPLETE = 3,
    DISCONNECTION_COMPLETE = 5,
    AUTHENTICATION_COMPLETE = 6,
    CONNECTION_TIMEOUT = 8,
};

struct PairingState {
    uint8_t local_capability, local_oob, local_authentication, local_key_size;
    uint8_t local_key[48], local_random[16], local_commitment[16], shared_key[24];
    uint8_t remote_capability, remote_oob, remote_authentication, remote_key_size;
    uint8_t remote_key[48], remote_random[16], remote_commitment[16];
    uint8_t major_type, minor_type, length, state, protocol, passkey_bit;
    uint8_t local_confirm, remote_confirm;
    uint32_t passkey;
    void *workspace;
};

_Static_assert(sizeof(struct PairingState) == 208 &&
                   offsetof(struct PairingState, workspace) == 204,
               "Pairing workspace");

static const char esco_disconnect_fields[] = "1H11A";

void lmp_esco_close(LmpConnection *connection, uint8_t reason)
{
    EscoConnection *esco = connection->esco;
    if (!esco)
        return;
    if (reason)
        hci_event(DISCONNECTION_COMPLETE, esco_disconnect_fields, 0, esco->handle, reason,
                  esco->link_type, connection->link->address);
    interrupt_lock();
    lmp_free(connection->esco);
    connection->esco = NULL;
    interrupt_unlock();
    connection->stage = 10;
    connection->esco_state = 0;
}

void lmp_authentication_complete(unsigned handle, unsigned status)
{
    hci_event(AUTHENTICATION_COMPLETE, byte_handle_fields, status, (uint16_t)handle);
}

void lmp_connection_complete(RadioLink *link, uint8_t status, unsigned handle, unsigned type)
{
    hci_event(CONNECTION_COMPLETE, page_complete_fields, status, handle, link->address, type, 0);
    task_delay(1);
}

void lmp_role_open(LmpConnection *connection)
{
    if (connection->role_switch)
        return;
    RoleSwitch *change = malloc(sizeof *change);
    connection->role_switch = change;
    if (!change) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    memset(change, 0, sizeof *change);
    change->timer = change->timeout = UINT8_MAX;
}

void lmp_role_close(LmpConnection *connection)
{
    interrupt_lock();
    RoleSwitch *change = connection->role_switch;
    if (change) {
        if (change->timer != UINT8_MAX) {
            slot_timer_release(change->timer);
            change->timer = UINT8_MAX;
        }
        if (change->timeout != UINT8_MAX) {
            slot_timer_release(change->timeout);
            change->timeout = UINT8_MAX;
        }
        free(change);
        connection->role_switch = NULL;
        connection->switch_role = 0;
    }
    interrupt_unlock();
}

void lmp_cipher_close(LmpConnection *connection)
{
    if (connection->cipher) {
        lmp_free(connection->cipher);
        connection->cipher = NULL;
    }
}

static void release_services(LmpConnection *connection)
{
    lmp_receive(connection);
    interrupt_lock();
    if (connection->audio_open && connection->audio_ready)
        semaphore_post(connection->audio_ready);
    interrupt_unlock();

    if (connection->pairing) {
        if (connection->pairing->workspace)
            lmp_free(connection->pairing->workspace);
        lmp_free(connection->pairing);
        connection->pairing = NULL;
    }
    lmp_cipher_close(connection);
    if (connection->encryption_timer) {
        timer_cancel(connection->encryption_timer);
        connection->encryption_timer = 0;
    }
    if (connection->timer) {
        timer_cancel(connection->timer);
        connection->timer = 0;
    }
    if (connection->remote_name) {
        lmp_free(connection->remote_name);
        connection->remote_name = NULL;
    }
    if (connection->link && connection->link->esco)
        radio_voice_close(connection->link);
    lmp_esco_close(connection, connection->error);
    sniff_detach(connection);
    lmp_role_close(connection);
}

static bool release_pending(LmpConnection *connection)
{
    bool ready = true;
    interrupt_lock();
    ListHead *head = &connection->pending_acl;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        next = entry->next;
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (packet->discard || packet->audio == 1) {
            list_join(next, entry->previous);
            receive_release(packet);
        } else if (!packet->audio) {
            ready = false;
        }
    }
    interrupt_unlock();
    return ready;
}

static void report_detach(LmpConnection *connection)
{
    if (connection->state & SILENT_DETACH) {
        connection->detaching = 1;
        connection->state = 0;
    } else if (connection->state & CONNECTED) {
        connection->state &= ~CONNECTED;
        connection->detaching = 1;
        hci_event(DISCONNECTION_COMPLETE, status_fields, 0, connection->handle, connection->error);
        task_delay(2);
    } else if (connection->state & CONNECTING) {
        connection->detaching = 1;
        connection->state &= ~CONNECTING;
        lmp_connection_complete(connection->link, connection->error, 0, 1);
    }
}

void lmp_release_connections(void)
{
    for (LmpConnection *connection = connections; connection != connections + BR_EDR_LINKS;
         ++connection) {
        if (!connection->handle || !(connection->state & DETACH_SENT))
            continue;
        release_services(connection);
        if (!release_pending(connection)) {
            task_delay(2);
            continue;
        }
        report_detach(connection);
        RadioLink *link = connection->link;
        if (!link || link->received.next != &link->received)
            continue;
        task_delay(40);
        link = connection->link;
        connection->link = NULL;
        radio_link_release(link);
        connection->state = 0;
        connection->handle = 0;
        connection->link = NULL;
        connection->detaching = 0;
        lmp_scan_enable(hci_info.scan_enable);
        hci_event(0xfe, opcode_reason, 0, 0);
    }
}

void lmp_connection_timeout(void *context)
{
    LmpConnection *connection = context;
    timer_cancel(connection->timer);
    connection->timer = 0;
    if (connection->state & CONNECTED &&
        (connection->encryption & 4 || !hci_info.encryption_required))
        return;
    if (connection->link) {
        lmp_detach(connection, CONNECTION_TIMEOUT);
        lmp_release_connections();
    }
}
