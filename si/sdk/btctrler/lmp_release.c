#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/acl_receive.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_scan.h"
#include "sdk/btctrler/lmp_slave_key.h"
#include "sdk/btctrler/radio_link.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/sniff.h"
#include "sdk/btctrler/transport.h"
#include "sdk/btctrler/voice_port.h"
#include "kernel/buffer.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"
#include "kernel/task.h"
#include "kernel/task_timer.h"
#include "kernel/trace.h"
#include <stdlib.h>
#include <string.h>

void lmp_random_rejected(LmpConnection *connection)
{
    lmp_detach(connection, HCI_REMOTE_USER_TERMINATED);
}

void lmp_connection_complete(RadioLink *link, uint8_t status, unsigned handle, unsigned type)
{
    lmp_emit_event(HCI_EVENT_CONNECTION_COMPLETE, page_complete_fields, status, handle,
                   link->address, type, 0);
    task_delay(1);
}

void lmp_role_open(LmpConnection *connection)
{
    if (connection->role_switch)
        return;
    connection->role_switch = malloc(sizeof *connection->role_switch);
    if (!connection->role_switch) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    memset(connection->role_switch, 0, sizeof *connection->role_switch);
    connection->role_switch->timer = UINT8_MAX;
    connection->role_switch->timeout = UINT8_MAX;
}

void lmp_role_close(LmpConnection *connection)
{
    interrupt_lock();
    if (connection->role_switch) {
        if (connection->role_switch->timer != UINT8_MAX) {
            slot_timer_release(connection->role_switch->timer);
            connection->role_switch->timer = UINT8_MAX;
        }
        if (connection->role_switch->timeout != UINT8_MAX) {
            slot_timer_release(connection->role_switch->timeout);
            connection->role_switch->timeout = UINT8_MAX;
        }
        free(connection->role_switch);
        connection->role_switch = NULL;
        connection->switch_role = 0;
    }
    interrupt_unlock();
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
        timer_cancel_once(connection->encryption_timer);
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

static int release_pending(LmpConnection *connection)
{
    int ready = 1;
    interrupt_lock();
    /* The static RX pool returns the block header to its free list.
     * Packet links remain intact until the next allocation, which the
     * interrupt lock excludes throughout this walk. */
    ListHead *head = &connection->pending_acl;
    for (ReceivePacket *packet = (ReceivePacket *)head->next; (ListHead *)packet != head;
         packet = (ReceivePacket *)packet->queue.next) {
        if (packet->discard || packet->audio == 1) {
            list_join(packet->queue.next, packet->queue.previous);
            receive_release(packet);
        } else if (!packet->audio) {
            ready = 0;
        }
    }
    interrupt_unlock();
    return ready;
}

static void report_detach(LmpConnection *connection)
{
    /* The host has asked for the name only and knows of no connection. */
    if (connection->state & NAME_ONLY) {
        connection->detaching = 1;
        connection->state = 0;
    } else if (connection->state & CONNECTED) {
        connection->state &= ~CONNECTED;
        connection->detaching = 1;
        lmp_emit_event(HCI_EVENT_DISCONNECTION_COMPLETE, "1H1", 0, connection->handle,
                       connection->error);
        task_delay(2);
    } else if (connection->state & CONNECTING) {
        connection->detaching = 1;
        connection->state &= ~CONNECTING;
        uint8_t reason = connection->error;
        lmp_connection_complete(connection->link, reason, 0, LINK_TYPE_ACL);
    }
}

static inline bool list_empty(const ListHead *head)
{
    return head->next == head;
}

void lmp_release_connections(void)
{
    /* What the last packet and the events above need to get out. */
    enum { RELEASE_TICKS = 40 };
    for (LmpConnection *connection = connections; connection < connections + BR_EDR_LINKS;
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
        if (!link || !list_empty(&link->received))
            continue;
        task_delay(RELEASE_TICKS);
        link = connection->link;
        connection->link = NULL;
        radio_link_release(link);
        connection->state = 0;
        connection->handle = 0;
        connection->link = NULL;
        connection->detaching = 0;
        lmp_scan_enable(hci_info.scan_enable);
        lmp_emit_event(HCI_EVENT_TEST_CONNECTION, "11", 0, 0);
    }
}

void lmp_connection_timeout(void *context)
{
    LmpConnection *connection = context;
    timer_cancel(connection->timer);
    connection->timer = 0;
    if (connection->state & CONNECTED &&
        (connection->encryption & ENCRYPTED || !hci_info.encryption_required))
        return;
    if (connection->link) {
        lmp_detach(connection, HCI_CONNECTION_TIMEOUT);
        lmp_release_connections();
    }
}

static const char esco_disconnect_fields[] = "1H11A";

void radio_acl_enable(RadioLink *link)
{
    link->acl_enabled |= ACL_ENABLED;
}

void lmp_free(void *data)
{
    trace_caller();
    buffer_check(data);
    buffer_release(data);
}

void lmp_esco_close(LmpConnection *connection, uint8_t reason)
{
    EscoConnection *esco = connection->esco;
    if (!esco)
        return;
    if (reason)
        lmp_emit_event(HCI_EVENT_DISCONNECTION_COMPLETE, esco_disconnect_fields, 0, esco->handle,
                       reason, esco->link_type, connection->link->address);
    interrupt_lock();
    lmp_free(connection->esco);
    connection->esco = NULL;
    interrupt_unlock();
    connection->stage = LMP_CONNECTED;
    connection->esco_state = 0;
}

void lmp_authentication_complete(unsigned handle, unsigned status)
{
    lmp_emit_event(HCI_EVENT_AUTHENTICATION_COMPLETE, "1H", status, (uint16_t)handle);
}
