#include "driver/mmu.h"
#include "system/context.h"
#include "driver/br23.h"
#include "system/fault.h"
#include <string.h>

enum {
    MMU_ENABLE = 1u << 0,
    TABLE_WRITE = 1u << 4,
    PAGE_MASK = 0x1fff,
    VALID = 1u << 13,
    GROUP = 32,
    VECTOR_BASE = 0x2bf00,
    TABLE_BASE = 0x2c000,
    TABLE_SIZE = PAGE_COUNT * sizeof(uint16_t),
    RAM_LIMIT = 0x2ff80
};

/* Linker boundary after the last statically allocated object in BR23 RAM. */
extern uint8_t __heap_start[];

/* Each set bit represents a free page. The second level has a bit for
 * each nonempty word so the allocator can take the highest page first. */
typedef struct {
    uint32_t available[PAGE_COUNT / GROUP];
    uint32_t groups[2];
    uintptr_t begin, end;
    unsigned bytes;
    uint16_t first, limit, used, capacity;
} PagePool;

_Static_assert(sizeof(PagePool) == 220 && offsetof(PagePool, groups) == 192 &&
                   offsetof(PagePool, used) == 216,
               "physical RAM");

/* Generic mappings publish the low byte before updating the valid bit
 * in the high byte. Use byte accesses for these packed hardware tags.
 * The context switch replaces aligned entries as complete halfwords. */
typedef struct __attribute__((packed)) {
    uint16_t page : 13;
    uint16_t valid : 1;
    uint16_t reserved : 2;
} PageTag;

_Static_assert(sizeof(PageTag) == sizeof(uint16_t) && _Alignof(PageTag) == 1, "BR23 page tag");
_Static_assert(TABLE_BASE % _Alignof(uint16_t) == 0, "BR23 task page table");

static bool translated;
PageTag *page_table;
uintptr_t page_limit;
PagePool page_pool;

bool mmu_translated(void)
{
    return translated;
}

/* Startup installs one virtual window. Until then page numbers are physical. */
#define PAGE_INDEX(address) (((address) - (translated ? VIRTUAL_BASE : 0u)) / PAGE_SIZE)

static unsigned page_count(unsigned bytes)
{
    return (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
}

#define MARK_FREE(number)                                                                          \
    do {                                                                                           \
        const unsigned page = (number);                                                            \
        const unsigned word = page / GROUP;                                                        \
        page_pool.available[word] |= 1u << (page % GROUP);                                         \
        page_pool.groups[page / (GROUP * GROUP)] |= 1u << (word % GROUP);                          \
    } while (0)

static void add_extent(uintptr_t start, uintptr_t end)
{
    for (unsigned i = page_count(start); i < end / PAGE_SIZE; i++)
        MARK_FREE(i);
}

void mmu_init(void)
{
    uintptr_t start = (uintptr_t)__heap_start;
    uintptr_t after_table = TABLE_BASE + TABLE_SIZE;
    if ((VECTOR_BASE - start) / PAGE_SIZE > PAGE_COUNT)
        memory_layout_fault();
    memset(&page_pool, 0, sizeof page_pool);
    add_extent(start, VECTOR_BASE);
    add_extent(after_table, RAM_LIMIT);
    page_pool.first = page_count(start);
    page_pool.limit = RAM_LIMIT / PAGE_SIZE;
    page_pool.begin = page_pool.first * PAGE_SIZE;
    page_pool.end = RAM_LIMIT;
    page_pool.bytes = VECTOR_BASE - page_pool.begin + RAM_LIMIT - after_table;
    page_pool.capacity = page_pool.bytes / PAGE_SIZE;

    MMU->control |= MMU_ENABLE;
    MMU->begin = TABLE_BASE;
    MMU->end = after_table - 1;
    MMU->control |= TABLE_WRITE;
    memset((void *)TABLE_BASE, 0, TABLE_SIZE);
    MMU->control &= ~TABLE_WRITE;
    page_table = (PageTag *)TABLE_BASE;
    translated = true;
    page_limit = VIRTUAL_BASE + PAGE_COUNT * PAGE_SIZE;
}

void mmu_disable(void)
{
    MMU->control &= ~MMU_ENABLE;
}

/* Keep both bitmap levels and the allocation count together at each
 * page transfer. Generic mappings open the write gate per entry. The
 * stack switch holds it across the entire mapped prefix. */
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
                page_pool.groups[word / GROUP] &= ~(1u << (word % GROUP));                         \
            page_pool.used++;                                                                      \
            (result) = word * GROUP + bit;                                                         \
        }                                                                                          \
    } while (0)

#define RELEASE_PAGE(number)                                                                       \
    do {                                                                                           \
        const uint16_t released = (number);                                                        \
        if (page_pool.available[released / GROUP] & (1u << (released % GROUP)))                    \
            page_release_fault();                                                                  \
        MARK_FREE(released);                                                                       \
        if (!page_pool.used)                                                                       \
            page_release_fault();                                                                  \
        page_pool.used--;                                                                          \
    } while (0)

uintptr_t mmu_map(uintptr_t base, unsigned size)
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

void mmu_unmap(uintptr_t base, unsigned size)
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

uintptr_t mmu_extend(uintptr_t base, unsigned size)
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

void mmu_trim(uintptr_t base, unsigned size)
{
    unsigned index = PAGE_INDEX(base);
    uint16_t *entry = (uint16_t *)(page_table + index);
    MMU->control |= TABLE_WRITE;
    /* The stack prefix is contiguous. Only a valid tag advances the cursor. */
    for (unsigned i = 0; i < page_count(size); i++) {
        if (*entry & VALID) {
            RELEASE_PAGE(*entry & PAGE_MASK);
            *entry++ = 0;
        }
    }
    MMU->control &= ~TABLE_WRITE;
}

/* Transfer ownership of physical pages without copying stack data. */
void mmu_move(uintptr_t destination, uintptr_t source, unsigned size)
{
    uint16_t *from = (uint16_t *)(page_table + PAGE_INDEX(source));
    uint16_t *to = (uint16_t *)(page_table + PAGE_INDEX(destination));
    MMU->control |= TABLE_WRITE;
    for (unsigned i = 0; i < page_count(size); i++) {
        to[i] = from[i];
        from[i] = 0;
    }
    MMU->control &= ~TABLE_WRITE;
}
