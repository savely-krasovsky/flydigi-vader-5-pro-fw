#include "system/buffer_guard.h"
#include "driver/p33.h"

/* The pool has its own reset hook for header and alignment faults. */
void buffer_fault(void)
{
    p33_reset();
}

void buffer_check(void *data)
{
    if (data) {
        Buffer *buffer = (Buffer *)data - 1;
        BufferPool *pool = BUFFER_OWNER(buffer);
        CHECK_HEADERS(pool, &buffer->entry);
    }
}

BUFFER_QUERY_CODE unsigned buffer_capacity(BufferPool *pool, unsigned length)
{
    return buffer_count_packets(pool, length);
}
