#ifndef SI_RECORDS_H
#define SI_RECORDS_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    RECORD_MODEL = 21,
    RECORD_NEXT_MODE = 121,
    RECORD_SWITCH_FACTORY = 122,
    RECORD_SETTINGS = 123,
    RECORD_SWITCH_COLORS = 125
} RecordKey;
enum { MODE_SIGNATURE = 0x53, MODEL_DEFAULT = 128, MODEL_LAST = 145 };

typedef enum { PENDING_PAIR = 1, PENDING_CONNECT = 3 } PendingMode;

typedef struct {
    uint8_t prefix[16];
    uint8_t model;
    uint8_t suffix[15];
} ModelRecord;

typedef struct {
    uint8_t signature, mode, reserved, action;
} ModeRecord;

_Static_assert(sizeof(ModelRecord) == 32 && offsetof(ModelRecord, model) == 16, "model record");
_Static_assert(sizeof(ModeRecord) == 4 && offsetof(ModeRecord, action) == 3, "mode record");

enum { WAKE_ALTERNATE = 0xc6, WAKE_STANDARD = 0xff };
extern uint8_t startup_slot;
void records_load_settings(void);
void records_load_model(void);
int records_save_mode(PendingMode action);

int records_read(RecordKey key, void *data, unsigned size);
int records_write(RecordKey key, const void *data, unsigned size);

#endif
