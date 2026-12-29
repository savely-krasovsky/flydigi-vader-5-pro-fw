#include "apps/gamepad/settings/settings.h"
#include "base/state.h"
#include "apps/gamepad/include/records.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/settings/rumble_profile.h"
#include <string.h>

static SettingsState settings_values;
MODULE_STATE struct {
    ModelRecord record;
    uint8_t loaded;
} stored_model;
static ModeRecord next_mode;
MODULE_STATE uint8_t startup_slot = UINT8_MAX;

void records_load_model(void)
{
    if (stored_model.loaded)
        return;
    if (records_read(RECORD_MODEL, &stored_model.record, sizeof stored_model.record) !=
        sizeof stored_model.record) {
        memset(&stored_model.record, 0, sizeof stored_model.record);
        stored_model.record.model = MODEL_DEFAULT;
    } else if (stored_model.record.model > MODEL_LAST) {
        stored_model.record.model = MODEL_DEFAULT;
    }
    stored_model.loaded = 1;
}

uint8_t settings_model(void)
{
    records_load_model();
    return stored_model.record.model;
}

void settings_save_model(uint8_t number)
{
    records_load_model();
    if (stored_model.record.model == number)
        return;
    stored_model.record.model = number;
    records_write(RECORD_MODEL, &stored_model.record, sizeof stored_model.record);
}

int records_save_mode(PendingMode action)
{
    /* The reserved byte keeps its value. */
    next_mode.signature = MODE_SIGNATURE;
    next_mode.mode = mode_state()->mode;
    next_mode.action = action;
    return records_write(RECORD_NEXT_MODE, &next_mode, sizeof next_mode);
}

enum { LAST_SLOT = 8, DEFAULT_OPTION = 4 };

void records_load_settings(void)
{
    SettingsRecord settings;
    records_read(RECORD_SETTINGS, &settings, sizeof settings);
    if (settings.signature == SETTINGS_SIGNATURE) {
        settings_values.startup_option = settings.option;
        startup_slot = settings.slot > LAST_SLOT ? 0 : settings.slot;
        rumble_set_profile(settings.rumble);
        settings_values.wake_variant = settings.wake;
        if (settings_values.wake_variant != WAKE_ALTERNATE)
            settings_values.wake_variant = WAKE_STANDARD;
    } else {
        settings_values.startup_option = DEFAULT_OPTION;
        startup_slot = 0;
        rumble_set_profile(RUMBLE_DEFAULT);
        settings_values.wake_variant = WAKE_STANDARD;
    }

    /* Two of the stored settings are read, but have no effect. */
    settings_values.startup_option = DEFAULT_OPTION;
    rumble_set_profile(RUMBLE_DEFAULT);
}

uint8_t settings_startup_slot(void)
{
    return startup_slot;
}

void settings_set_startup_slot(uint8_t slot)
{
    startup_slot = slot;
}

const SettingsState *settings_state(void)
{
    return &settings_values;
}

void settings_set_wake_variant(uint8_t value)
{
    settings_values.wake_variant = value;
}

void settings_set_startup_option(uint8_t value)
{
    settings_values.startup_option = value;
}

const ModeRecord *settings_load_mode(void)
{
    records_read(RECORD_NEXT_MODE, &next_mode, sizeof next_mode);
    return next_mode.signature == MODE_SIGNATURE ? &next_mode : NULL;
}

void settings_clear_mode(void)
{
    next_mode.word = 0;
    records_write(RECORD_NEXT_MODE, &next_mode, sizeof next_mode);
}
