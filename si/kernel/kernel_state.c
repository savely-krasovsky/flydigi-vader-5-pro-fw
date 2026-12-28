#include "kernel/kernel_state.h"
#include "kernel/heap_internal.h"

/* The reset code copies this from flash. The clear of the BSS leaves it. */
#pragma data_seg(".mem_data")
bool memory_ready = false;
Block *heap_end = NULL;
unsigned heap_minimum = 0;
unsigned heap_available = 0;

Block free_list __attribute__((section(".mem_bss")));
Stacks stacks __attribute__((section(".mem_bss")));
