#ifndef SI_SETTINGS_H
#define SI_SETTINGS_H

#include "storage/router.h"
#include <stddef.h>

enum { MODE_SIGNATURE = 0x53, MODEL_DEFAULT = 128, MODEL_LAST = 145 };

enum { SETTINGS_SIGNATURE = 0x55 };

typedef struct {
    uint8_t signature, option, slot, rumble, reserved, wake;
    uint8_t tail[18];
} SettingsRecord;

_Static_assert(sizeof(SettingsRecord) == 24 && offsetof(SettingsRecord, wake) == 5,
               "stored settings");

typedef enum { PENDING_PAIR = 1, PENDING_CONNECT = 3 } PendingMode;

typedef struct {
    uint8_t prefix[16];
    uint8_t model;
    uint8_t suffix[15];
} ModelRecord;

/* Startup consumes these four bytes with a single word clear. */
typedef union {
    uint32_t word;
    struct {
        uint8_t signature, mode, reserved, action;
    };
} ModeRecord;

_Static_assert(sizeof(ModelRecord) == 32 && offsetof(ModelRecord, model) == 16, "model record");
_Static_assert(sizeof(ModeRecord) == 4 && _Alignof(ModeRecord) == 4, "mode word");
_Static_assert(offsetof(ModeRecord, signature) == 0 && offsetof(ModeRecord, mode) == 1 &&
                   offsetof(ModeRecord, reserved) == 2 && offsetof(ModeRecord, action) == 3,
               "mode record");

enum { WAKE_ALTERNATE = 0xc6, WAKE_STANDARD = 0xff };

/* The stored settings that are not held by another module. Loading them also
 * sets the rumble level and the startup slot. */
typedef struct {
    uint8_t startup_option;
    uint8_t wake_variant;
} SettingsState;

const SettingsState *settings_state(void);
void settings_set_wake_variant(uint8_t value);
void settings_set_startup_option(uint8_t value);

void records_load_settings(void);
void records_load_model(void);
uint8_t settings_model(void);
void settings_save_model(uint8_t number);
int records_save_mode(PendingMode action);

/* The slot number that a stored setting selects at startup. */
uint8_t settings_startup_slot(void);
void settings_set_startup_slot(uint8_t slot);

/* The mode saved before a reset, or NULL. It is used once: clear it. */
const ModeRecord *settings_load_mode(void);
void settings_clear_mode(void);

#endif
