#include "system/stack.h"
#include "driver/br23.h"
#include "driver/mmu.h"
#include "system/scheduler.h"
#include <string.h>

enum {
    WORD_BITS = 32,
    STACK_PAGES = STACK_SLOTS * WORD_BITS,
    GUARD_BYTE = 0x5a,
    GUARD_WORD = 0x5a5a5a5a
};

typedef struct {
    uintptr_t base;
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

static Stacks stacks;

void stack_init(void)
{
    stacks.begin = VIRTUAL_BASE;
    stacks.bytes = STACK_PAGES * PAGE_SIZE;
    stacks.end = stacks.begin + stacks.bytes;
    stacks.first = 0;
    stacks.capacity = stacks.limit = STACK_PAGES;
    stacks.used = 0;
    memset(stacks.slots, 0, sizeof stacks.slots);
    for (unsigned i = stacks.first; i < stacks.limit; i++)
        stacks.available[i / WORD_BITS] |= 1u << (i % WORD_BITS);
}

static unsigned find_range(unsigned count)
{
    unsigned length = 0;
    for (unsigned i = stacks.first; i < stacks.limit; i++) {
        if (stacks.available[i / WORD_BITS] & (1u << (i % WORD_BITS)))
            length++;
        else
            length = 0;
        if (length >= count)
            return i + 1 - count;
    }
    p33_reset();
    return 0;
}

/* Task stack sizes are whole pages. Only the top page containing the
 * initial context needs a physical page while the task is inactive. */
uint32_t *stack_allocate(unsigned bytes)
{
    unsigned count = bytes / PAGE_SIZE;
    unsigned first = find_range(count);
    for (unsigned i = first; i < first + count; i++) {
        uint32_t mask = 1u << (i % WORD_BITS);
        if (!(stacks.available[i / WORD_BITS] & mask))
            p33_reset();
        stacks.available[i / WORD_BITS] &= ~mask;
    }
    uintptr_t base = stacks.begin + first * PAGE_SIZE;
    unsigned slot = 0;
    while (slot < STACK_SLOTS && stacks.slots[slot].base)
        slot++;
    if (slot == STACK_SLOTS) {
        p33_reset();
    } else {
        stacks.slots[slot] = (Reservation){base, bytes};
        stacks.used++;
    }
    mmu_map(base + bytes - PAGE_SIZE, PAGE_SIZE);
    return (uint32_t *)base;
}

void stack_release(uint32_t *base)
{
    unsigned pages = 0;
    for (unsigned i = 0; i < STACK_SLOTS; i++) {
        if (stacks.slots[i].base == (uintptr_t)base) {
            pages = stacks.slots[i].size / PAGE_SIZE;
            stacks.slots[i] = (Reservation){0, 0};
            stacks.used--;
        }
    }
    unsigned first = ((uintptr_t)base - stacks.begin) / PAGE_SIZE;
    for (unsigned i = first; i < first + pages; i++) {
        uint32_t mask = 1u << (i % WORD_BITS);
        if (stacks.available[i / WORD_BITS] & mask)
            p33_reset();
        stacks.available[i / WORD_BITS] |= mask;
    }
    mmu_unmap((uintptr_t)base, pages * PAGE_SIZE);
}

/* PI32v2 exception return consumes these three words before restoring
 * the general registers. The register pattern identifies an unused
 * register in a post-mortem stack trace. */
typedef struct {
    void (*entry)(void);
    uint32_t return_address, status;
    uint32_t general[16];
} Context;

_Static_assert(sizeof(Context) == 76 && offsetof(Context, general) == 12, "PI32v2 context");

uint32_t *stack_prepare(uint32_t *top, void (*entry)(void))
{
    Context *frame = (Context *)(top + 1 - sizeof(Context) / sizeof *top);
    frame->entry = entry;
    frame->return_address = 0x5555aaa3;
    frame->status = 0;
    frame->general[0] = 0;
    for (unsigned i = 1; i < 16; i++) {
        unsigned marker = (i / 10) * 16 + i % 10;
        frame->general[i] = marker * 0x01010101u;
    }
    return (uint32_t *)frame;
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

static void stack_fault(void)
{
    p33_reset();
}

static void switch_complete(void)
{
    scheduler.running = scheduler.selected;
    SWI_CLEAR = 1;
}

Task *stack_switch(void)
{
    Task *next = scheduler.selected;
    Task *running = scheduler.running;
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
    switch_complete();
    return next;
}
