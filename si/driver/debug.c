#include "driver/debug.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "system/interrupt.h"
#include <string.h>

/* BR23 locks the debug registers on each write of the same key.
 * Read the lock state first: writing the key twice undoes the change. */
enum { DEBUG_KEY = 0xe7, GUARD_BYTES = 16, GUARD_FILL = 0x5a };

typedef struct {
    volatile uint32_t control, key;
    uint32_t reserved[2];
    volatile uint32_t stack_high, stack_low, ram_high, ram_low;
    uint32_t unused[4];
    volatile uint32_t flash_end, flash_start;
} DebugBounds;

_Static_assert(offsetof(DebugBounds, stack_high) == 16 && offsetof(DebugBounds, flash_end) == 48,
               "BR23 debug windows");

typedef struct {
    volatile uint32_t control, status, stack_high, stack_low;
} CoreDebug;

_Static_assert(offsetof(CoreDebug, stack_high) == 8, "PI32v2 stack bounds");

#define BOUNDS       ((DebugBounds *)0x101040)
#define CORE_DEBUG   ((CoreDebug *)0x10f0d0)
#define DEBUG_ENABLE (*(volatile uint32_t *)0x10f1c0)

extern uint8_t __irq_stack_guard[], __irq_stack_top[];
extern uint8_t __ram_code_start[], __ram_code_end[];
extern uint8_t __flash_start[], __flash_end[];

void debug_stack_init(void)
{
    memset(__irq_stack_guard, GUARD_FILL, GUARD_BYTES);
    memset(__irq_stack_top, GUARD_FILL, GUARD_BYTES);
}

static void debug_unlock(void)
{
    while (!(BOUNDS->key & 1))
        BOUNDS->key = DEBUG_KEY;
}

static void debug_lock(void)
{
    while (BOUNDS->key & 1)
        BOUNDS->key = DEBUG_KEY;
}

static void debug_enable(volatile uint32_t *reg, unsigned mask)
{
    debug_unlock();
    *reg |= mask;
    debug_lock();
}

/* The assembly entry always saves a complete exception frame. This
 * board resets immediately, without a diagnostic console. */
void fault_reset(void)
{
    p33_reset();
}

void debug_start(void)
{
    interrupt_register(IRQ_EXCEPTION, 2, fault_entry);
    for (unsigned mask = 1u << 29; mask >= (1u << 24); mask >>= 1)
        debug_enable(&CACHE_CONTROL, mask);
    debug_enable(&CORE_DEBUG->control, 1);
    debug_enable(&CORE_DEBUG->control, 2);
    debug_enable(&CORE_DEBUG->control, 4);
    debug_enable(&DEBUG_ENABLE, 1);

    debug_unlock();
    BOUNDS->flash_start = (uintptr_t)__flash_start;
    BOUNDS->flash_end = (uintptr_t)__flash_end;
    debug_lock();

    memset(__ram_code_start, 0xff, 64);
    debug_unlock();
    BOUNDS->control &= ~(1u << 10);
    BOUNDS->stack_low = (uintptr_t)__irq_stack_guard;
    BOUNDS->stack_high = (uintptr_t)__irq_stack_guard + GUARD_BYTES - 1;
    BOUNDS->control |= 1u << 11;
    BOUNDS->control |= 1u << 10;
    debug_lock();

    debug_unlock();
    BOUNDS->control &= ~(1u << 8);
    BOUNDS->ram_low = (uintptr_t)__ram_code_start;
    BOUNDS->ram_high = (uintptr_t)__ram_code_end - 1;
    BOUNDS->control |= 1u << 9;
    BOUNDS->control |= 1u << 8;
    debug_lock();

    debug_unlock();
    CORE_DEBUG->stack_high = (uintptr_t)__irq_stack_top;
    CORE_DEBUG->stack_low = (uintptr_t)__irq_stack_guard + GUARD_BYTES;
    debug_lock();
}
