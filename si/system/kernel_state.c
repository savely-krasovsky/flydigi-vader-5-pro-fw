#include "system/kernel_state.h"
#include "system/heap_internal.h"

/* BR23 copies the allocator state from flash before starting the
 * scheduler. It precedes the clock tables, outside the BSS clear. */
bool memory_ready __attribute__((section(".data.allocator"))) = false;
Heap heap __attribute__((section(".data.allocator"))) = {.end = NULL};

PagePool page_pool;
PageTag *page_table;
uintptr_t page_limit;
Stacks stacks;
Mutex crc_lock;
