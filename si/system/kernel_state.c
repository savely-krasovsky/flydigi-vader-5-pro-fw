#include "system/kernel_state.h"

/* The boot code, page allocator and context switch share the BR23 RAM
 * layout. Keep storage separate from the initializer and its users. */
bool memory_ready;
PagePool page_pool;
PageTag *page_table;
uintptr_t page_limit;
Stacks stacks;
Mutex crc_lock;
