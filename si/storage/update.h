#ifndef SI_UPDATE_H
#define SI_UPDATE_H

#include "system/semaphore.h"

enum { UPDATE_BUFFER = 512 };
enum { UPDATE_WRITE, UPDATE_START, UPDATE_VERIFY, UPDATE_COMMIT };
enum { UPDATE_BEGIN = 1, UPDATE_DATA, UPDATE_END };

typedef struct {
    uint32_t length, crc;
    uint16_t chunk_size;
} UpdateRequest;

typedef struct {
    uint32_t base, size, erased_until, written;
    uint16_t chunk_size, expected_crc;
    uint32_t length;
    uint8_t reserved[64];
    uint8_t *buffer;
    uint16_t capacity;
    Semaphore ready;
    int (*accepted)(int error);
    void (*begin_check)(void);
    uint16_t (*compute)(uint16_t seed, const void *data, uint16_t size);
    int (*verified)(int match);
    int (*complete)(int error);
} Update;

_Static_assert(offsetof(UpdateRequest, chunk_size) == 8, "Update request");
_Static_assert(sizeof(Update) == 196 && offsetof(Update, chunk_size) == 16 &&
                   offsetof(Update, length) == 20 && offsetof(Update, buffer) == 88 &&
                   offsetof(Update, ready) == 96 && offsetof(Update, accepted) == 176 &&
                   offsetof(Update, complete) == 192,
               "Update task context");

void update_task(void);
void update_cancel(void);
void update_abort(void);
int update_ack(int error);
int update_checked(int match);
int update_complete(int error);
void update_restart(void *argument);
int update_submit(unsigned action, const void *data, uint16_t length);
int update_wait(void);

#endif
