#include "storage/records.h"
#include "reconstruction/ram.h"
#include <string.h>

void records_load_model(void)
{
    if (controller.model_loaded)
        return;
    ModelRecord *record = &controller.identity;
    if (records_read(RECORD_MODEL, record, sizeof *record) != sizeof *record) {
        memset(record, 0, sizeof *record);
        record->model = MODEL_DEFAULT;
    } else if (record->model > MODEL_LAST)
        record->model = MODEL_DEFAULT;
    controller.model_loaded = 1;
}

int records_save_mode(PendingMode action)
{
    /* Preserve byte two of the previous record. */
    next_mode.signature = MODE_SIGNATURE;
    next_mode.mode = controller.mode;
    next_mode.action = action;
    return records_write(RECORD_NEXT_MODE, &next_mode, sizeof next_mode);
}
