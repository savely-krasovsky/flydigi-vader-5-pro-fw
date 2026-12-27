#include "storage/records.h"
#include "reconstruction/initial.h"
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

enum { LAST_SLOT = 8, DEFAULT_OPTION = 4 };

void records_load_settings(void)
{
    SettingsRecord settings;
    records_read(RECORD_SETTINGS, &settings, sizeof settings);
    if (settings.signature == SETTINGS_SIGNATURE) {
        controller.startup_option = settings.option;
        runtime.startup_slot = settings.slot > LAST_SLOT ? 0 : settings.slot;
        controller.rumble.profile = settings.rumble;
        controller.wake_variant = settings.wake;
        if (controller.wake_variant != WAKE_ALTERNATE)
            controller.wake_variant = WAKE_STANDARD;
    } else {
        controller.startup_option = DEFAULT_OPTION;
        runtime.startup_slot = 0;
        controller.rumble.profile = RUMBLE_DEFAULT;
        controller.wake_variant = WAKE_STANDARD;
    }

    /* SI overwrites the two stored settings even on a valid read. */
    controller.startup_option = DEFAULT_OPTION;
    controller.rumble.profile = RUMBLE_DEFAULT;
}
