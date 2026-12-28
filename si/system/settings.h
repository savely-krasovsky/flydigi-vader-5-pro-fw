#ifndef SI_RECORDS_H
#define SI_RECORDS_H

#include <stddef.h>
#include "storage/router.h"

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
void records_load_settings(void);
void records_load_model(void);
int records_save_mode(PendingMode action);

#endif
