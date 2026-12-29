#include "apps/gamepad/link/upload.h"
#include <stdbool.h>
#include <string.h>

static bool valid_size(uint8_t size)
{
    return size >= 1 && size <= CHUNK_SIZE;
}

static void upload_reset(Upload *upload)
{
    upload->next = 0;
    upload->used = 0;
}

static UploadResult reject(Upload *upload)
{
    upload_reset(upload);
    return UPLOAD_REJECTED;
}

UploadResult upload_append(Upload *upload, const Chunk *chunk)
{
    if (!upload || !chunk || !upload->buffer || !upload->complete)
        return UPLOAD_REJECTED;

    uint8_t index = chunk->index;
    uint8_t total = chunk->count;
    uint8_t size = chunk->size;
    if (!total || !valid_size(size))
        return reject(upload);
    if (index != upload->next || upload->used + size > upload->capacity)
        return reject(upload);

    /* Main repeats the total with each chunk. SI uses the latest total even
     * when it has changed, and calls back before releasing the buffer. */
    upload->next = index + 1;
    memcpy(upload->buffer + upload->used, chunk->data, size);
    upload->used += size;
    if (upload->next < total)
        return UPLOAD_MORE;

    upload->complete(upload->buffer, upload->used);
    upload_reset(upload);
    return UPLOAD_COMPLETE;
}
