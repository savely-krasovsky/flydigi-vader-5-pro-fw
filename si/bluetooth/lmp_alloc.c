/* BR23 Classic LMP uses short calls from synchronous connection
 * allocation to the controller's RX pool and its exhaustion report. */
#pragma code_seg(".text.classic_lmp_code.common")
#include "bluetooth/lmp_voice.h"
#include "system/fault.h"
#include "bluetooth/bulk_pool.h"
#include <string.h>

enum { FIRST_SYNC_HANDLE = 1, LAST_SYNC_HANDLE = 11 };

static uint8_t last_sync_handle = FIRST_SYNC_HANDLE;

void lmp_dump(void)
{
    buffer_inspect(rx_pool());
}

void *lmp_malloc(unsigned size)
{
    void *data = buffer_alloc(rx_pool(), size);
    if (!data) {
        lmp_dump();
        return NULL;
    }
    memset(data, 0, size);
    return data;
}

EscoConnection *lmp_esco_open(LmpConnection *connection)
{
    if (!connection->esco) {
        connection->esco = lmp_malloc(sizeof *connection->esco);
        if (connection->esco) {
            /* The controller clears the record again after publishing it. */
            memset(connection->esco, 0, sizeof *connection->esco);
            connection->esco->owner = connection;
            if (last_sync_handle >= LAST_SYNC_HANDLE)
                last_sync_handle = FIRST_SYNC_HANDLE;
            else
                ++last_sync_handle;
            connection->esco->handle = last_sync_handle;
            return connection->esco;
        }
    }
    cpu_assert_debug();
    for (;;) {
    }
}

#pragma code_seg()

uint8_t lmp_has_esco(void)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->esco)
            return true;
    return false;
}

bool lmp_active_esco(void)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->handle && c->esco)
            return true;
    return false;
}
