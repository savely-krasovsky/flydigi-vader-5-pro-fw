#include "system/kernel_state.h"
#include "system/heap_internal.h"

/* BR23 copies the allocator state from flash before starting the
 * scheduler. It precedes the clock tables, outside the BSS clear. */
#pragma data_seg(".mem_data")
bool memory_ready = false;
Block *heap_end = NULL;
unsigned heap_minimum = 0;
unsigned heap_available = 0;

Block free_list __attribute__((section(".mem_bss")));
Stacks stacks __attribute__((section(".mem_bss")));
PageTag *page_table;
uintptr_t page_limit;
PagePool page_pool;
Mutex crc_lock;
