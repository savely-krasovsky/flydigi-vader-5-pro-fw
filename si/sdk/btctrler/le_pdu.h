#ifndef SI_LE_PDU_H
#define SI_LE_PDU_H

#include "include_lib/btctrler/format.h"
#include "sdk/btctrler/le_procedure.h"
#include "sdk/btctrler/le_submit.h"
#include "kernel/assert.h"

/* The body of the two variadic functions that send a control PDU. The format
 * has to be their last named parameter. */
#define LE_SEND_PDU(link, sent, opcode, format)                                                    \
    do {                                                                                           \
        LeLink *target = (link);                                                                   \
        va_list args;                                                                              \
        va_start(args, format);                                                                    \
        unsigned size = packet_size(format, args);                                                 \
        va_end(args);                                                                              \
        BR23_ASSERT(size < sizeof target->control_packet);                                         \
        target->control_packet[0] = (opcode);                                                      \
        unsigned length = 1;                                                                       \
        if (format) {                                                                              \
            va_start(args, format);                                                                \
            length += packet_encode(target->control_packet + 1, format, args);                     \
            va_end(args);                                                                          \
        }                                                                                          \
        le_send_control(target->slot, (sent), LE_CONTROL_LLID, target->control_packet, length);    \
    } while (0)

void le_control_pdu(LeLink *link, unsigned opcode, const char *format, ...);
void le_run_procedure(LeLink *link, const struct LeReceive *packet);

#endif
