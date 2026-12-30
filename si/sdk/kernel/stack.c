#include "kernel/stack.h"
#include "kernel/context.h"
#include "kernel/fault.h"
#include "kernel/kernel_state.h"
#include "kernel/scheduler.h"
#include "kernel/scheduler_state.h"
#include "kernel/mmu.h"
#include <string.h>

void vStackMemoryInit(void)
{
    stacks.begin = VIRTUAL_BASE;
    stacks.end = stacks.begin + STACK_PAGES * PAGE_SIZE;
    stacks.bytes = stacks.end - stacks.begin;
    stacks.first = 0;
    stacks.capacity = stacks.limit = STACK_PAGES;
    stacks.used = 0;
    memset(stacks.slots, 0, sizeof stacks.slots);
    for (unsigned i = stacks.first; i < stacks.limit; i++)
        stacks.available[i / PAGES_PER_WORD] |= 1u << (i % PAGES_PER_WORD);
}

enum { GUARD_BYTE = 0x5a, GUARD_WORD = 0x5a5a5a5a };

/* The first page stays unmapped. The running task owns the whole pages from
 * the guard up to its saved context. */
static KERNEL_RAM(core) uintptr_t spare_begin(const uint32_t *base)
{
    return (uintptr_t)base + PAGE_SIZE;
}

static KERNEL_RAM(core) unsigned spare_size(Task *task, uintptr_t begin)
{
    uintptr_t pointer = (uintptr_t)task->stack_pointer;
    return (pointer & ~(PAGE_SIZE - 1u)) - begin;
}

static uint32_t page_bit(unsigned index)
{
    return 1u << (index & (PAGES_PER_WORD - 1u));
}

/* Return the exclusive end of the first run of free virtual pages. */
static uint16_t range_end(unsigned count)
{
    uint16_t length = 0;
    for (uint16_t i = stacks.first; i < stacks.limit; i++) {
        if (stacks.available[i / PAGES_PER_WORD] & page_bit(i))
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
        if (!(stacks.available[i / PAGES_PER_WORD] & page_bit(i)))
            allocation_fault();
        stacks.available[i / PAGES_PER_WORD] &= ~page_bit(i);
    }
    reserve_stack(first, bytes);
    uint8_t *base = (uint8_t *)(stacks.begin + first * PAGE_SIZE);
    vmalloc_(base + bytes - PAGE_SIZE, PAGE_SIZE);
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
        if (stacks.available[i / PAGES_PER_WORD] & page_bit(i))
            allocation_fault();
        stacks.available[i / PAGES_PER_WORD] |= page_bit(i);
    }
    vfree_(base, pages * PAGE_SIZE);
}

static KERNEL_RAM(core) void transfer_stack(Task *running, Task *next)
{
    if (running == next)
        return;

    uint8_t *from = (uint8_t *)spare_begin(stack_base(running));
    if ((uintptr_t)running->stack_pointer < (uintptr_t)from)
        stack_fault();
    unsigned old_size = spare_size(running, (uintptr_t)from);

    uint8_t *to = (uint8_t *)spare_begin(stack_base(next));
    if ((uintptr_t)next->stack_pointer < (uintptr_t)to)
        stack_fault();
    unsigned new_size = spare_size(next, (uintptr_t)to);
    if (*(uint32_t *)from != GUARD_WORD)
        stack_fault();

    /* Pages at and above the saved stack pointer stay with their
     * task. Reassign only the unused prefix below the live stack. */
    int difference = (int)old_size - (int)new_size;
    if (difference > 0) {
        mmu_trim((uintptr_t)(from + new_size), difference);
        mmu_move((uintptr_t)to, (uintptr_t)from, new_size);
    } else if (difference < 0) {
        mmu_extend((uintptr_t)(to + old_size), -difference);
        mmu_move((uintptr_t)to, (uintptr_t)from, old_size);
    } else {
        /* Equal reservations still need their page mappings moved. */
        mmu_move((uintptr_t)to, (uintptr_t)from, old_size);
    }
    if (new_size > sizeof(uint32_t))
        memset(to, GUARD_BYTE, sizeof(uint32_t));
}

/* Called only from context_irq after the outgoing register file has
 * been saved on USP. The interrupt stack belongs to the scheduler. Keep
 * RETS across the page transfers without spilling a second context to
 * SSP. The IRQ resumes directly with the selected task in r0, outside
 * the ordinary C return convention. */
KERNEL_RAM(core) void stack_switch(void)
{
    unsigned resume;
    __asm__ volatile("%0 = rets" : "=r"(resume) : : "memory");
    Task *next = selected_tasks[0];
    Task *running = running_tasks[0];
    transfer_stack(running, next);
    scheduler_switched();
    __asm__ volatile("r0 = %[task]\n"
                     "rets = %[resume]"
                     :
                     : [task] "r"(next), [resume] "r"(resume)
                     : "r0", "memory");
}

/* PI32v2 exception return consumes these three words before restoring
 * the general registers. The register pattern identifies an unused
 * register in a post-mortem stack trace. */
typedef struct {
    TaskEntry entry;
    uint32_t return_address, status;
    uint32_t general[16];
} Context;

_Static_assert(sizeof(Context) == 76 && offsetof(Context, general) == 12, "PI32v2 context");

/* A task never returns, so this address is only a mark in a dump. */
enum { NO_RETURN = 0x5555aaa3 };

uint32_t *stack_prepare(uint32_t *top, TaskEntry entry, void *arg)
{
    Context *frame = (Context *)((uintptr_t)top + sizeof *top - sizeof(Context));
    frame->general[0] = (uintptr_t)arg;
    frame->status = 0;
    frame->entry = entry;
    frame->return_address = NO_RETURN;
    frame->general[1] = 0x01010101;
    frame->general[2] = 0x02020202;
    frame->general[3] = 0x03030303;
    frame->general[4] = 0x04040404;
    frame->general[5] = 0x05050505;
    frame->general[6] = 0x06060606;
    frame->general[7] = 0x07070707;
    frame->general[8] = 0x08080808;
    frame->general[9] = 0x09090909;
    frame->general[10] = 0x10101010;
    frame->general[11] = 0x11111111;
    frame->general[12] = 0x12121212;
    frame->general[13] = 0x13131313;
    frame->general[14] = 0x14141414;
    frame->general[15] = 0x15151515;
    return (uint32_t *)frame;
}

void stack_activate(Task *task)
{
    uintptr_t begin = spare_begin(stack_base(task));
    vmalloc_((void *)begin, spare_size(task, begin));
    memset((void *)begin, GUARD_BYTE, sizeof(uint32_t));
}

KERNEL_RAM(idle) uint32_t *stack_base(Task *task)
{
    return task->stack;
}
