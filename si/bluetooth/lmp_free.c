/* The Classic LMP release pair shares a short call and the same
 * interrupt gate as the receive interrupt. */
#pragma code_seg(".text.classic_lmp_code.common")
#include "bluetooth/lmp_release.h"
#include "bluetooth/lmp_receive.h"
#include "reconstruction/literals.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/transport.h"
#include "system/interrupt.h"
#include "system/trace.h"

enum { DISCONNECTION_COMPLETE = 5, AUTHENTICATION_COMPLETE = 6 };

static const char esco_disconnect_fields[] = "1H11A";

void radio_acl_enable(RadioLink *link)
{
    link->acl_enabled |= 1;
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
        lmp_emit_event(DISCONNECTION_COMPLETE, esco_disconnect_fields, 0, esco->handle, reason,
                       esco->link_type, connection->link->address);
    interrupt_lock();
    lmp_free(connection->esco);
    connection->esco = NULL;
    interrupt_unlock();
    connection->stage = LMP_CONNECTED;
    connection->esco_state = 0;
}

void lmp_authentication_complete(unsigned handle, unsigned status)
{
    lmp_emit_event(AUTHENTICATION_COMPLETE, literals.byte_handle_fields, status, (uint16_t)handle);
}
