#ifndef SI_PAIRING_H
#define SI_PAIRING_H

#include "bluetooth/hci.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
#include "kernel/task.h"

void pairing_reset(void);

/* Both the standalone PAIR command and SELECT with a pairing action
 * let a pending disconnect settle for one tick before the reset. */
static inline void mode_pair(void)
{
    if (controller.disconnect_pending) {
        bluetooth_disconnect();
        task_delay(1);
    }
    records_save_mode(PENDING_PAIR);
    pairing_reset();
}

#endif
