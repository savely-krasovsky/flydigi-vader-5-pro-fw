#include "bluetooth/le_service.h"
#include "system/heap.h"

/* Radio slots and the accept list release storage directly. The link
 * layer uses the same allocator through its service entry point. */
void le_release(void *data)
{
    free(data);
}

void le_free(void *memory)
{
    le_release(memory);
}
