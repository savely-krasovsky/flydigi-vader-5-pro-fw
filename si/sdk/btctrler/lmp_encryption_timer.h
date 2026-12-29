#ifndef SI_LMP_ENCRYPTION_TIMER_H
#define SI_LMP_ENCRYPTION_TIMER_H

#include "sdk/btctrler/lmp.h"
#include "kernel/task_timer.h"

void lmp_request_encryption(LmpConnection *connection);
void lmp_encryption_timeout(void *context);

static inline void lmp_cancel_encryption_timer(LmpConnection *connection)
{
    if (connection->encryption_timer) {
        timer_cancel_once(connection->encryption_timer);
        connection->encryption_timer = 0;
    }
}

#endif
