#include "bluetooth/bulk_pool.h"
#include <string.h>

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
