#include "system/stack_pages.h"
#include "system/fault.h"
#include "system/kernel_state.h"
#include "system/scheduler.h"
#include <string.h>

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
        if (stacks.available[i / PAGES_PER_WORD] & page_bit(i))
            allocation_fault();
        stacks.available[i / PAGES_PER_WORD] |= page_bit(i);
    }
    mmu_unmap((uintptr_t)base, pages * PAGE_SIZE);
}

static void transfer_stack(Task *running, Task *next)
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
_Noreturn void stack_switch(void)
{
    unsigned resume;
    __asm__ volatile("%0 = rets" : "=r"(resume) : : "memory");
    Task *next = selected_tasks[0];
    Task *running = running_tasks[0];
    transfer_stack(running, next);
    scheduler_switched();
    __asm__ volatile("r0 = %[task]\n"
                     "rets = %[resume]\n"
                     "rts"
                     :
                     : [task] "r"(next), [resume] "r"(resume)
                     : "r0", "memory");
    __builtin_unreachable();
}
