/* The Classic LMP release pair shares a short call and the same
 * interrupt gate as the receive interrupt. */
#pragma code_seg(".text.classic_lmp_code.release")
#include "bluetooth/lmp_release.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/transport.h"
#include "system/interrupt.h"
#include "system/trace.h"

enum { DISCONNECTION_COMPLETE = 5 };

static const char esco_disconnect_fields[] = "1H11A";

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
