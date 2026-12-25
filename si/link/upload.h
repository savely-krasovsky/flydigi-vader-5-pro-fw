#ifndef SI_UPLOAD_H
#define SI_UPLOAD_H

#include "base/wire.h"

typedef void (*UploadComplete)(const uint8_t *buffer, uint16_t size);

typedef struct {
    uint8_t *buffer;
    uint16_t capacity;
    uint8_t next;
    uint16_t used;
    UploadComplete complete;
} Upload;

typedef enum { UPLOAD_REJECTED = 1, UPLOAD_MORE, UPLOAD_COMPLETE } UploadResult;

UploadResult upload_append(Upload *upload, const Chunk *chunk);

#endif
