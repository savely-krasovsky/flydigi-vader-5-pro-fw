#ifndef SI_UPLOAD_H
#define SI_UPLOAD_H

#include "apps/gamepad/link/wire.h"

typedef void (*UploadComplete)(const uint8_t *buffer, uint16_t size);

typedef struct {
    uint8_t *buffer;
    uint16_t capacity;
    uint8_t next;
    uint16_t used;
    UploadComplete complete;
} Upload;

_Static_assert(sizeof(Upload) == 16 && offsetof(Upload, complete) == 12, "PI32 upload");
_Static_assert(offsetof(Upload, next) == 6 && offsetof(Upload, used) == 8, "upload progress");

typedef enum { UPLOAD_REJECTED = 1, UPLOAD_MORE, UPLOAD_COMPLETE } UploadResult;

UploadResult upload_append(Upload *upload, const Chunk *chunk);

#endif
