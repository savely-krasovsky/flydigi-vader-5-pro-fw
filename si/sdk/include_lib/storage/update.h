#ifndef SI_UPDATE_H
#define SI_UPDATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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

_Static_assert(sizeof(UpdateRequest) == 12 && offsetof(UpdateRequest, crc) == 4 &&
                   offsetof(UpdateRequest, chunk_size) == 8,
               "Update request");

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
