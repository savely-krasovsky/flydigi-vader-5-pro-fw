#ifndef SI_INQUIRY_EVENT_H
#define SI_INQUIRY_EVENT_H

#include "bluetooth/inquiry.h"
#include "bluetooth/transport.h"
#include "reconstruction/catalog.h"

/* Both cancellation paths and the final controller callback finish the
 * active inquiry before posting the same HCI completion event. */
static inline void lmp_inquiry_complete(void)
{
    enum { INQUIRY_COMPLETE = 1 };
    inquiry_cancel();
    lmp_emit_event(INQUIRY_COMPLETE, catalog.opcode_only, 0);
}

#endif
