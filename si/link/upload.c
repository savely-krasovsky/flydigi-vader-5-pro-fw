#include "link/upload.h"
#include <string.h>

UploadResult upload_append(Upload *upload, const Chunk *chunk)
{
    if (!upload || !chunk || !upload->buffer || !upload->complete)
        return UPLOAD_REJECTED;

    uint8_t total = chunk->count;
    uint8_t size = chunk->size;
    if (!total || !size || size > CHUNK_SIZE || chunk->index != upload->next ||
        upload->used + size > upload->capacity) {
        upload->next = 0;
        upload->used = 0;
        return UPLOAD_REJECTED;
    }

    /* Main repeats the total with each chunk. SI uses the latest total even
     * when it has changed, and calls back before releasing the buffer. */
    upload->next = chunk->index + 1;
    memcpy(upload->buffer + upload->used, chunk->data, size);
    upload->used += size;
    if (upload->next < total)
        return UPLOAD_MORE;

    upload->complete(upload->buffer, upload->used);
    upload->next = 0;
    upload->used = 0;
    return UPLOAD_COMPLETE;
}
