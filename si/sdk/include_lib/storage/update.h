#ifndef SI_UPDATE_H
#define SI_UPDATE_H

#include "kernel/semaphore.h"
#include <stdbool.h>

enum { UPDATE_BUFFER = 512 };
/* The messages of the update task. */
enum { UPDATE_WRITE, UPDATE_START, UPDATE_VERIFY, UPDATE_COMMIT };
/* The actions of update_submit(). */
enum { UPDATE_BEGIN = 1, UPDATE_DATA, UPDATE_END };
/* update_status() after the check of the image. */
enum { IMAGE_ACCEPTED = 1, IMAGE_REJECTED = 2 };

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

_Static_assert(sizeof(UpdateRequest) == 12 && offsetof(UpdateRequest, crc) == 4 &&
                   offsetof(UpdateRequest, chunk_size) == 8,
               "Update request");
_Static_assert(sizeof(Update) == 196 && offsetof(Update, size) == 4 &&
                   offsetof(Update, erased_until) == 8 && offsetof(Update, written) == 12 &&
                   offsetof(Update, chunk_size) == 16 && offsetof(Update, expected_crc) == 18 &&
                   offsetof(Update, length) == 20 && offsetof(Update, buffer) == 88 &&
                   offsetof(Update, capacity) == 92 && offsetof(Update, ready) == 96,
               "Update task context");
_Static_assert(offsetof(Update, accepted) == 176 && offsetof(Update, begin_check) == 180 &&
                   offsetof(Update, compute) == 184 && offsetof(Update, verified) == 188 &&
                   offsetof(Update, complete) == 192,
               "Update callbacks");

void update_cancel(void);
void update_abort(void);
int update_ack(int error);
int update_checked(int match);
int update_complete(int error);
void update_restart(void *argument);

bool update_begin(uint32_t crc, uint32_t length, uint16_t capacity);
bool update_fits(unsigned length);
int update_write_chunk(const void *data, uint16_t length);
int update_submit(unsigned action, const void *data, unsigned length);
int update_wait(void);

uint8_t update_status(void);
void update_set_status(uint8_t status);

#endif
