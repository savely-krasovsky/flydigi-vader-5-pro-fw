#include "system/stack.h"
#include "system/fault.h"
#include "driver/mmu.h"
#include "system/scheduler.h"
#include <string.h>

enum { WORD_BITS = 32, GUARD_BYTE = 0x5a, GUARD_WORD = 0x5a5a5a5a };

typedef struct {
    uint32_t *base;
    unsigned size;
} Reservation;

typedef struct {
    uint32_t available[STACK_SLOTS];
    uintptr_t begin, end;
    unsigned bytes;
    uint16_t first, limit, capacity;
    Reservation slots[STACK_SLOTS];
    uint8_t used;
} Stacks;

_Static_assert(sizeof(Stacks) == 204 && offsetof(Stacks, first) == 72 &&
                   offsetof(Stacks, slots) == 80 && offsetof(Stacks, used) == 200,
               "task stacks");

_Static_assert(STACK_PAGES *PAGE_SIZE <= UINT16_MAX, "stack arena byte offsets");

static Stacks stacks;

static uint32_t page_bit(unsigned index)
{
    return 1u << (index & (WORD_BITS - 1u));
}

void stack_init(void)
{
    stacks.begin = VIRTUAL_BASE;
    stacks.bytes = STACK_PAGES * PAGE_SIZE;
    stacks.end = stacks.begin + stacks.bytes;
    stacks.first = 0;
    stacks.capacity = stacks.limit = STACK_PAGES;
    stacks.used = 0;
    memset(stacks.slots, 0, sizeof stacks.slots);
    for (uint16_t i = stacks.first; i < stacks.limit; i++)
        stacks.available[i / WORD_BITS] |= page_bit(i);
}

/* Return the exclusive end of the first run of free virtual pages. */
static uint16_t range_end(unsigned count)
{
    uint16_t length = 0;
    for (uint16_t i = stacks.first; i < stacks.limit; i++) {
        if (stacks.available[i / WORD_BITS] & page_bit(i))
            length++;
        else
            length = 0;
        if (length >= count)
            return i + 1;
    }
    allocation_fault();
    return 0;
}

static void reserve_stack(uint16_t first, unsigned bytes)
{
    for (uint8_t slot = 0; slot < STACK_SLOTS; slot++) {
        if (stacks.slots[slot].base)
            continue;
        stacks.slots[slot] = (Reservation){(uint32_t *)(stacks.begin + first * PAGE_SIZE), bytes};
        stacks.used++;
        return;
    }
    allocation_fault();
}

/* Task stack sizes are whole pages. Only the top page containing the
 * initial context needs a physical page while the task is inactive. */
uint32_t *stack_allocate(unsigned bytes)
{
    uint16_t count = bytes / PAGE_SIZE;
    uint16_t end = range_end(count);
    uint16_t first = end - count;
    for (uint16_t i = first; i < end; i++) {
        if (!(stacks.available[i / WORD_BITS] & page_bit(i)))
            allocation_fault();
        stacks.available[i / WORD_BITS] &= ~page_bit(i);
    }
    reserve_stack(first, bytes);
    uint8_t *base = (uint8_t *)(stacks.begin + first * PAGE_SIZE);
    mmu_map((uintptr_t)(base + bytes - PAGE_SIZE), PAGE_SIZE);
    return (uint32_t *)base;
}

void stack_release(uint32_t *base)
{
    uint16_t pages = 0;
    for (unsigned i = 0; i < STACK_SLOTS; i++) {
        if (stacks.slots[i].base == base) {
            pages = stacks.slots[i].size / PAGE_SIZE;
            stacks.slots[i] = (Reservation){0, 0};
            stacks.used--;
        }
    }
    uint16_t offset = (uintptr_t)base - stacks.begin;
    uint16_t first = offset / PAGE_SIZE;
    for (uint16_t i = first; i < first + pages; i++) {
        if (stacks.available[i / WORD_BITS] & page_bit(i))
            allocation_fault();
        stacks.available[i / WORD_BITS] |= page_bit(i);
    }
    mmu_unmap((uintptr_t)base, pages * PAGE_SIZE);
}

uint32_t *stack_base(Task *task)
{
    return task->stack;
}

static uintptr_t spare_begin(Task *task)
{
    return (uintptr_t)stack_base(task) + PAGE_SIZE;
}

static unsigned spare_size(Task *task, uintptr_t begin)
{
    uintptr_t pointer = (uintptr_t)task->stack_pointer;
    return (pointer & ~(PAGE_SIZE - 1u)) - begin;
}

void stack_activate(Task *task)
{
    uintptr_t begin = spare_begin(task);
    mmu_map(begin, spare_size(task, begin));
    memset((void *)begin, GUARD_BYTE, sizeof(uint32_t));
}

Task *stack_switch(void)
{
    Task *next = selected_tasks[0];
    Task *running = running_tasks[0];
    if (running != next) {
        uintptr_t from = spare_begin(running);
        if ((uintptr_t)running->stack_pointer < from)
            stack_fault();
        uintptr_t to = spare_begin(next);
        if ((uintptr_t)next->stack_pointer < to)
            stack_fault();
        unsigned old_size = spare_size(running, from);
        unsigned new_size = spare_size(next, to);
        if (*(uint32_t *)from != GUARD_WORD)
            stack_fault();

        /* Pages at and above the saved stack pointer stay with their
         * task. Reassign only the unused prefix below the live stack. */
        if (old_size > new_size)
            mmu_trim(from + new_size, old_size - new_size);
        else if (old_size < new_size)
            mmu_extend(to + old_size, new_size - old_size);
        mmu_move(to, from, old_size < new_size ? old_size : new_size);
        if (new_size > sizeof(uint32_t))
            memset((void *)to, GUARD_BYTE, sizeof(uint32_t));
    }
    scheduler_switched();
    return next;
}
