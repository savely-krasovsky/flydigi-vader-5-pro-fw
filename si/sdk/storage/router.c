#include "storage/router.h"
#include "system/syscfg_id.h"

int records_read(RecordKey key, void *data, uint16_t size)
{
    return syscfg_read(key, data, size);
}

int records_write(RecordKey key, const void *data, uint16_t size)
{
    return syscfg_write(key, (void *)data, size);
}
