#ifndef SI_LE_PDU_H
#define SI_LE_PDU_H

#include "bluetooth/format.h"
#include "bluetooth/le_procedure.h"
#include "bluetooth/le_tx.h"
#include "system/assert.h"

/* The two variadic entry points have different fixed argument counts.
 * Restart the argument list for encoding only when a format is present.
 * The format argument must name the last fixed parameter. */
#define LE_SEND_PDU(link, sent, opcode, format)                                                    \
    do {                                                                                           \
        enum { CONTROL_LLID = 3 };                                                                 \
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
        le_send_control(target->slot, (sent), CONTROL_LLID, target->control_packet, length);       \
    } while (0)

void le_control_pdu(LeLink *link, unsigned opcode, const char *format, ...);
void le_run_procedure(LeLink *link, const struct LeReceive *packet);
void le_queue_procedure(LeLink *link, const uint16_t *actions);

#endif
