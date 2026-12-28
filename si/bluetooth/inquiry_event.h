#ifndef SI_INQUIRY_EVENT_H
#define SI_INQUIRY_EVENT_H

#include "bluetooth/commands.h"
#include "bluetooth/hci_codes.h"
#include "bluetooth/inquiry.h"
#include "bluetooth/transport.h"

int inquiry_complete(InquiryResult *result);
void inquiry_cancel(void);

/* The internal cancel command and the final controller callback use the
 * Classic event buffer. The HCI cancel path uses the command encoder. */
static inline void lmp_inquiry_complete(void)
{
    inquiry_cancel();
    lmp_emit_event(HCI_EVENT_INQUIRY_COMPLETE, opcode_only, 0);
}

#endif
