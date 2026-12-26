#ifndef SI_LE_PDU_H
#define SI_LE_PDU_H

#include "bluetooth/format.h"
#include "bluetooth/le_procedure.h"
#include "bluetooth/le_tx.h"

extern const char ll_feature_fields[];
extern const char ll_vendor_fields[];
extern const char ll_version_fields[];
extern const char ll_length_fields[];

static inline void le_check_pdu(const LeLink *link, const char *format, va_list args)
{
    unsigned size = packet_size(format, args);
    if (size >= sizeof link->control_packet) {
        cpu_assert_debug();
        for (;;) {
        }
    }
}

static inline void le_send_pdu(LeLink *link, void (*sent)(void *), unsigned opcode,
                               const char *format, va_list args)
{
    enum { CONTROL_LLID = 3 };
    link->control_packet[0] = opcode;
    unsigned length = 1;
    if (format)
        length += packet_encode(link->control_packet + 1, format, args);
    le_send_control(link->slot, sent, CONTROL_LLID, link->control_packet, length);
}

void le_control_pdu(LeLink *link, unsigned opcode, const char *format, ...);
void le_run_procedure(LeLink *link, const struct LeReceive *packet);
void le_queue_procedure(LeLink *link, const uint16_t *actions);

#endif
