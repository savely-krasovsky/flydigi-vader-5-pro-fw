#ifndef SI_INQUIRY_EVENT_H
#define SI_INQUIRY_EVENT_H

#include "bluetooth/inquiry.h"
#include "bluetooth/transport.h"
#include "reconstruction/catalog.h"

/* The internal cancel command and the final controller callback use the
 * Classic event buffer. The HCI cancel path uses the command encoder. */
static inline void lmp_inquiry_complete(void)
{
    enum { INQUIRY_COMPLETE = 1 };
    inquiry_cancel();
    lmp_emit_event(INQUIRY_COMPLETE, catalog.opcode_only, 0);
}

#endif
