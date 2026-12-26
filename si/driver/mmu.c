#include "driver/mmu.h"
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

typedef struct {
    uint8_t translated;
    uint16_t *table;
    uintptr_t limit;
} PageWindow;

/* Each set bit represents a free page. The second level has a bit for
 * each nonempty word so the allocator can take the highest page first. */
typedef struct {
    uint32_t available[PAGE_COUNT / GROUP];
    uint32_t groups[2];
    uintptr_t begin, end;
    unsigned bytes;
    uint16_t first, limit, used, capacity;
} PagePool;

_Static_assert(sizeof(PageWindow) == 12 && offsetof(PageWindow, table) == 4, "TLB window");
_Static_assert(sizeof(PagePool) == 220 && offsetof(PagePool, groups) == 192 &&
                   offsetof(PagePool, used) == 216,
               "physical RAM");

PageWindow page_window;
PagePool page_pool;

static unsigned page_count(unsigned bytes)
{
    return (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
}

static void mark_free(unsigned page)
{
    unsigned word = page / GROUP;
    page_pool.available[word] |= 1u << (page % GROUP);
    page_pool.groups[word / GROUP] |= 1u << (word % GROUP);
}

static void add_extent(uintptr_t start, uintptr_t end)
{
    for (unsigned i = page_count(start); i < end / PAGE_SIZE; i++)
        mark_free(i);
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
    page_window.table = (uint16_t *)TABLE_BASE;
    page_window.translated = 1;
    page_window.limit = VIRTUAL_BASE + PAGE_COUNT * PAGE_SIZE;
}

void mmu_disable(void)
{
    MMU->control &= ~MMU_ENABLE;
}

uint8_t leading_zeros(unsigned value)
{
    return __builtin_pi32v2_clz(value);
}

static uint16_t acquire(void)
{
    unsigned low = page_pool.groups[0], high = page_pool.groups[1];
    if (!(low | high))
        return UINT16_MAX;

    unsigned word = high ? 63 - leading_zeros(high) : 31 - leading_zeros(low);
    unsigned bit = 31 - leading_zeros(page_pool.available[word]);
    page_pool.available[word] &= ~(1u << bit);
    if (!page_pool.available[word])
        page_pool.groups[word / GROUP] &= ~(1u << (word % GROUP));
    page_pool.used++;
    return word * GROUP + bit;
}

static void release(uint16_t entry)
{
    unsigned page = entry & PAGE_MASK;
    if (page_pool.available[page / GROUP] & (1u << (page % GROUP)))
        page_release_fault();
    mark_free(page);
    if (!page_pool.used)
        page_release_fault();
    page_pool.used--;
}

uintptr_t mmu_origin(void)
{
    return page_window.translated ? VIRTUAL_BASE : 0;
}

uintptr_t mmu_limit(void)
{
    return page_window.limit;
}

static uint16_t *entries(uintptr_t address)
{
    return page_window.table + (address - mmu_origin()) / PAGE_SIZE;
}

static int has_space(unsigned pages)
{
    if (!pages)
        return 0;
    if (pages <= (unsigned)page_pool.capacity - page_pool.used)
        return 1;
    page_map_fault();
    return 0;
}

uintptr_t mmu_map(uintptr_t base, unsigned size)
{
    unsigned count = page_count(size);
    if (!has_space(count))
        return MAP_FAILED;
    uint16_t *entry = entries(base);
    while (count--) {
        if (*entry & VALID)
            page_map_fault();
        MMU->control |= TABLE_WRITE;
        uint16_t page = acquire();
        *entry = (*entry & ~(VALID | PAGE_MASK)) | VALID | (page & PAGE_MASK);
        MMU->control &= ~TABLE_WRITE;
        entry++;
    }
    return base;
}

void mmu_unmap(uintptr_t base, unsigned size)
{
    uint16_t *entry = entries(base);
    for (unsigned i = 0; i < page_count(size); i++) {
        if (!(entry[i] & VALID))
            continue;
        release(entry[i]);
        MMU->control |= TABLE_WRITE;
        entry[i] &= ~VALID;
        MMU->control &= ~TABLE_WRITE;
    }
}

uintptr_t mmu_extend(uintptr_t base, unsigned size)
{
    unsigned count = page_count(size);
    if (!has_space(count))
        return MAP_FAILED;
    MMU->control |= TABLE_WRITE;
    uint16_t *entry = entries(base);
    while (count--)
        *entry++ = acquire() | VALID;
    MMU->control &= ~TABLE_WRITE;
    return base;
}

void mmu_trim(uintptr_t base, unsigned size)
{
    MMU->control |= TABLE_WRITE;
    uint16_t *entry = entries(base);
    for (unsigned i = 0; i < page_count(size); i++) {
        if (*entry & VALID) {
            release(*entry);
            *entry++ = 0;
        }
    }
    MMU->control &= ~TABLE_WRITE;
}

/* Transfer ownership of physical pages without copying stack data. */
void mmu_move(uintptr_t destination, uintptr_t source, unsigned size)
{
    MMU->control |= TABLE_WRITE;
    uint16_t *from = entries(source);
    uint16_t *to = entries(destination);
    for (unsigned i = 0; i < page_count(size); i++) {
        to[i] = from[i];
        from[i] = 0;
    }
    MMU->control &= ~TABLE_WRITE;
}
