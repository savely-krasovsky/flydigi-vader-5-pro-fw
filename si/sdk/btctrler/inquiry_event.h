#ifndef SI_INQUIRY_EVENT_H
#define SI_INQUIRY_EVENT_H

#include "include_lib/btstack/commands.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/inquiry.h"
#include "sdk/btctrler/transport.h"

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
