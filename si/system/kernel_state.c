#include "system/kernel_state.h"
#include "system/heap_internal.h"

/* BR23 copies the allocator state from flash before starting the
 * scheduler. It precedes the clock tables, outside the BSS clear. */
bool memory_ready __attribute__((section(".data.allocator"))) = false;
Block *heap_end __attribute__((section(".data.allocator"))) = NULL;
unsigned heap_minimum __attribute__((section(".data.allocator"))) = 0;
unsigned heap_available __attribute__((section(".data.allocator"))) = 0;

Block free_list;
PagePool page_pool;
PageTag *page_table;
uintptr_t page_limit;
Stacks stacks;
Mutex crc_lock;
