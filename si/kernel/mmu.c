#include "kernel/mmu.h"
#include "base/state.h"
#include "driver/br23.h"
#include "kernel/context.h"
#include "kernel/fault.h"
#include "kernel/kernel_state.h"
#include <string.h>

enum { MMU_ENABLE = 1u << 0, TABLE_WRITE = 1u << 4, PAGE_MASK = 0x1fff, VALID = 1u << 13 };

/* Each set bit represents a free page. The second level has a bit for
 * each nonempty word so the allocator can take the highest page first. */
typedef struct {
    uint32_t available[PAGE_COUNT / PAGES_PER_WORD];
    uint32_t groups[2];
    uintptr_t begin, end;
    unsigned bytes;
    uint16_t first, limit, used, capacity;
} PagePool;

_Static_assert(sizeof(PagePool) == 220 && offsetof(PagePool, groups) == 192 &&
                   offsetof(PagePool, used) == 216,
               "physical RAM");

/* The compiler writes a packed tag by bytes, the page before the valid bit.
 * The context switch writes a whole tag at once. */
typedef struct __attribute__((packed)) {
    uint16_t page : 13;
    uint16_t valid : 1;
    uint16_t reserved : 2;
} PageTag;

_Static_assert(sizeof(PageTag) == sizeof(uint16_t) && _Alignof(PageTag) == 1, "BR23 page tag");

static PageTag mmu_table[PAGE_COUNT] __attribute__((section(".mmu_tlb_segment")));

bool mmu_enabled;

MODULE_STATE PagePool page_pool;
MODULE_STATE PageTag *page_table;
uintptr_t page_limit;

/* Startup installs one virtual window. Until then page numbers are physical. */
#define PAGE_INDEX(address) (((address) - (mmu_enabled ? VIRTUAL_BASE : 0u)) / PAGE_SIZE)

static inline __attribute__((always_inline)) unsigned page_count(unsigned bytes)
{
    return (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
}

#define MARK_FREE(number)                                                                          \
    do {                                                                                           \
        const unsigned page = (number);                                                            \
        const unsigned word = page / PAGES_PER_WORD;                                               \
        page_pool.available[word] |= 1u << (page % PAGES_PER_WORD);                                \
        page_pool.groups[word / PAGES_PER_WORD] |= 1u << (word % PAGES_PER_WORD);                  \
    } while (0)

#define PAGE_FLOOR(address) ((address) & ~(PAGE_SIZE - 1u))
#define PAGE_CEIL(address)  PAGE_FLOOR((address) + PAGE_SIZE - 1u)

void mmu_init(void)
{
    uintptr_t low = (uintptr_t)__heap_start;
    uintptr_t low_end = (uintptr_t)__heap_end;
    uintptr_t high = (uintptr_t)__heap_high_start;
    uintptr_t high_end = (uintptr_t)__heap_high_end;
    int pages = (int)((low_end - low) / PAGE_SIZE);
    if (pages > PAGE_COUNT)
        memory_layout_fault();
    memset(&page_pool, 0, sizeof page_pool);
    for (unsigned i = page_count(low); i < low_end / PAGE_SIZE; i++)
        MARK_FREE(i);
    for (unsigned i = page_count(high); i < high_end / PAGE_SIZE; i++)
        MARK_FREE(i);
    page_pool.begin = PAGE_CEIL(low);
    page_pool.end = PAGE_FLOOR(high_end);
    page_pool.bytes = PAGE_FLOOR(low_end) - page_pool.begin - PAGE_CEIL(high) + page_pool.end;
    page_pool.capacity =
        low_end / PAGE_SIZE - page_count(low) - page_count(high) + high_end / PAGE_SIZE;
    page_pool.first = page_count(low);
    page_pool.limit = high_end / PAGE_SIZE;

    MMU->control |= MMU_ENABLE;
    MMU->begin = (uintptr_t)mmu_table;
    MMU->end = (uintptr_t)mmu_table + sizeof mmu_table - 1;
    MMU->control |= TABLE_WRITE;
    memset(mmu_table, 0, sizeof mmu_table);
    MMU->control &= ~TABLE_WRITE;
    page_table = mmu_table;
    mmu_enabled = true;
    page_limit = VIRTUAL_BASE + PAGE_COUNT * PAGE_SIZE;
}

/* These are macros, as they are used in code in flash and in RAM. The highest
 * free page goes first. */
#define ACQUIRE_PAGE(result)                                                                       \
    do {                                                                                           \
        const unsigned low = page_pool.groups[0];                                                  \
        const unsigned high = page_pool.groups[1];                                                 \
        if (!(low | high)) {                                                                       \
            (result) = UINT16_MAX;                                                                 \
        } else {                                                                                   \
            const unsigned word = high ? 63 - leading_zeros(high) : 31 - leading_zeros(low);       \
            const unsigned bit = 31 - leading_zeros(page_pool.available[word]);                    \
            page_pool.available[word] &= ~(1u << bit);                                             \
            if (!page_pool.available[word])                                                        \
                page_pool.groups[word / PAGES_PER_WORD] &= ~(1u << (word % PAGES_PER_WORD));       \
            page_pool.used++;                                                                      \
            (result) = word * PAGES_PER_WORD + bit;                                                \
        }                                                                                          \
    } while (0)

#define RELEASE_PAGE(number)                                                                       \
    do {                                                                                           \
        const uint16_t released = (number);                                                        \
        if (page_pool.available[released / PAGES_PER_WORD] & (1u << (released % PAGES_PER_WORD)))  \
            page_release_fault();                                                                  \
        MARK_FREE(released);                                                                       \
        if (!page_pool.used)                                                                       \
            page_release_fault();                                                                  \
        page_pool.used--;                                                                          \
    } while (0)

KERNEL_RAM(mmu) uintptr_t mmu_map(uintptr_t base, unsigned size)
{
    unsigned count = page_count(size);
    if (!count)
        return MAP_FAILED;
    unsigned free_pages = page_pool.capacity - page_pool.used;
    if (free_pages < count) {
        page_map_fault();
        return MAP_FAILED;
    }
    unsigned index = PAGE_INDEX(base);
    for (unsigned i = 0; i < count; i++) {
        if (page_table[index].valid)
            page_map_fault();
        MMU->control |= TABLE_WRITE;
        uint16_t page;
        ACQUIRE_PAGE(page);
        PageTag *tag = &page_table[index];
        tag->page = page;
        tag->valid = 1;
        index++;
        MMU->control &= ~TABLE_WRITE;
    }
    return base;
}

KERNEL_RAM(mmu) void mmu_unmap(uintptr_t base, unsigned size)
{
    unsigned index = PAGE_INDEX(base);
    for (unsigned i = 0; i < page_count(size); i++, index++) {
        if (!page_table[index].valid)
            continue;
        RELEASE_PAGE(page_table[index].page);
        MMU->control |= TABLE_WRITE;
        page_table[index].valid = 0;
        MMU->control &= ~TABLE_WRITE;
    }
}

KERNEL_RAM(mmu) uintptr_t mmu_extend(uintptr_t base, unsigned size)
{
    unsigned count = page_count(size);
    unsigned index = PAGE_INDEX(base);
    if (!count)
        return MAP_FAILED;
    unsigned free_pages = page_pool.capacity - page_pool.used;
    if (free_pages < count) {
        page_map_fault();
        return MAP_FAILED;
    }
    MMU->control |= TABLE_WRITE;
    uint16_t *entry = (uint16_t *)(page_table + index);
    for (unsigned i = 0; i < count; i++) {
        uint16_t page;
        ACQUIRE_PAGE(page);
        *entry++ = page | VALID;
    }
    MMU->control &= ~TABLE_WRITE;
    return base;
}

KERNEL_RAM(mmu) void mmu_trim(uintptr_t base, unsigned size)
{
    unsigned index = PAGE_INDEX(base);
    uint16_t *entry = (uint16_t *)(page_table + index);
    MMU->control |= TABLE_WRITE;
    /* The pages below a saved context have no gap. */
    for (unsigned i = 0; i < page_count(size); i++) {
        if (*entry & VALID) {
            RELEASE_PAGE(*entry & PAGE_MASK);
            *entry++ = 0;
        }
    }
    MMU->control &= ~TABLE_WRITE;
}

/* No interrupt comes inside REP, so none can see a page at both places. REP
 * leaves the count that is still to do in its operand, also for zero pages. */
/* NOLINTBEGIN(readability-non-const-parameter,bugprone-infinite-loop): the
 * assembler code writes through both pointers and changes the count */
static KERNEL_RAM(mmu) void move_tags(uint16_t *to, uint16_t *from, unsigned count)
{
    uint16_t tag;
    do {
        __asm__ volatile(
            "rep %[count] {\n\t"
            "%[tag] = h[%[from]++=0]\n\t"
            "h[%[to]++=2] = %[tag]\n\t"
            "h[%[from]++=2] = %[empty]\n\t"
            "}"
            : [count] "+&r"(count), [tag] "=&r"(tag), [from] "+&r"(from), [to] "+&r"(to)
            : [empty] "r"(0)
            : "memory");
    } while (count);
}
/* NOLINTEND(readability-non-const-parameter,bugprone-infinite-loop) */

/* Transfer ownership of physical pages without copying stack data. */
KERNEL_RAM(mmu) void mmu_move(uintptr_t destination, uintptr_t source, unsigned size)
{
    uint16_t *to = (uint16_t *)(page_table + PAGE_INDEX(destination));
    uint16_t *from = (uint16_t *)(page_table + PAGE_INDEX(source));
    MMU->control |= TABLE_WRITE;
    move_tags(to, from, page_count(size));
    MMU->control &= ~TABLE_WRITE;
}
