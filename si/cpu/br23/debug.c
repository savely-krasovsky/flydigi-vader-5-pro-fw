#include "cpu/br23/debug.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "kernel/interrupt.h"
#include <string.h>

/* BR23 locks the debug registers on each write of the same key.
 * Read the lock state first: writing the key twice undoes the change. */
enum { DEBUG_KEY = 0xe7, GUARD_FILL = 0x5a };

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

static uint32_t irq_stack[512] __attribute__((used, section(".stack")));
uint32_t __irq_stack_guard[4] __attribute__((used, section(".stack_magic")));
uint32_t __irq_stack_upper_guard[4] __attribute__((used, section(".stack_magic0")));
uint32_t __data_guard[16] __attribute__((used, section(".data_magic")));

void debug_stack_init(void)
{
    memset(__irq_stack_guard, GUARD_FILL, sizeof __irq_stack_guard);
    memset(__irq_stack_upper_guard, GUARD_FILL, sizeof __irq_stack_upper_guard);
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

/* Each trap enable needs a separate write to the debug key. */
#define ENABLE_TRAP(reg, mask)                                                                     \
    do {                                                                                           \
        debug_unlock();                                                                            \
        (reg) |= (mask);                                                                           \
        debug_lock();                                                                              \
    } while (0)

/* CACHE_CONTROL, CoreDebug.control and DEBUG_ENABLE */
enum {
    PERIPHERAL_MMU = 1u << 29,
    INVALID_PERIPHERAL = 1u << 28,
    INVALID_INSTRUCTION_FETCH = 1u << 27,
    INVALID_DATA_LOAD = 1u << 26,
    INVALID_DATA_STORE = 1u << 25,
    INVALID_PERIPHERAL_CPU = 1u << 24,
    CORE_MISALIGNED = 1u << 0,
    CORE_ILLEGAL = 1u << 1,
    CORE_DIVIDE_ZERO = 1u << 2,
    PC_TRACE = 1u << 0
};

/* DebugBounds.control. The purpose of the mode bits is not known. */
enum {
    RAM_WINDOW = 1u << 8,
    RAM_WINDOW_MODE = 1u << 9,
    STACK_WINDOW = 1u << 10,
    STACK_WINDOW_MODE = 1u << 11
};

/* The assembly entry always saves a complete exception frame. This
 * board resets immediately, without a diagnostic console. */
void fault_reset(void)
{
    p33_reset();
}

static void enable_traps(void)
{
    ENABLE_TRAP(CACHE_CONTROL, PERIPHERAL_MMU);
    ENABLE_TRAP(CACHE_CONTROL, INVALID_PERIPHERAL);
    ENABLE_TRAP(CACHE_CONTROL, INVALID_INSTRUCTION_FETCH);
    ENABLE_TRAP(CACHE_CONTROL, INVALID_DATA_LOAD);
    ENABLE_TRAP(CACHE_CONTROL, INVALID_DATA_STORE);
    ENABLE_TRAP(CACHE_CONTROL, INVALID_PERIPHERAL_CPU);
    ENABLE_TRAP(CORE_DEBUG->control, CORE_MISALIGNED);
    ENABLE_TRAP(CORE_DEBUG->control, CORE_ILLEGAL);
    ENABLE_TRAP(CORE_DEBUG->control, CORE_DIVIDE_ZERO);
    ENABLE_TRAP(DEBUG_ENABLE, PC_TRACE);
}

/* The ranges that the core watches: the program in flash, the words below the
 * interrupt stack, the code in RAM and the stack itself. */
static void set_bounds(void)
{
    debug_unlock();
    BOUNDS->flash_start = (uintptr_t)__flash_start;
    BOUNDS->flash_end = (uintptr_t)__flash_end;
    debug_lock();

    memset(__data_guard, 0xff, sizeof __data_guard);
    debug_unlock();
    BOUNDS->control &= ~STACK_WINDOW;
    BOUNDS->stack_low = (uintptr_t)__irq_stack_guard;
    BOUNDS->stack_high = (uintptr_t)__irq_stack_guard + sizeof __irq_stack_guard - 1;
    BOUNDS->control |= STACK_WINDOW_MODE;
    BOUNDS->control |= STACK_WINDOW;
    debug_lock();

    debug_unlock();
    BOUNDS->control &= ~RAM_WINDOW;
    BOUNDS->ram_low = (uintptr_t)__ram_code_start;
    BOUNDS->ram_high = (uintptr_t)__ram_code_end - 1;
    BOUNDS->control |= RAM_WINDOW_MODE;
    BOUNDS->control |= RAM_WINDOW;
    debug_lock();

    debug_unlock();
    CORE_DEBUG->stack_high = (uintptr_t)__irq_stack_top;
    CORE_DEBUG->stack_low = (uintptr_t)__irq_stack_bottom;
    debug_lock();
}

void debug_start(void)
{
    interrupt_register(IRQ_EXCEPTION, 2, fault_entry);
    enable_traps();
    set_bounds();
}
