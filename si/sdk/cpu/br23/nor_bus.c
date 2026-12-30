#include "cpu/br23/nor_bus.h"
#include "driver/br23.h"
#include "driver/cpu/br23/asm/clock.h"
#include "kernel/interrupt.h"

#pragma code_seg(".ram_code.nor")

/* The mode in which the ROM gives the pins of the flash to SPI0. */
enum { SPI_ACCESS = 1 };

static volatile uint8_t nor_active;
static unsigned nor_clock = 48000000;

/* Wait on the tick counter of the core, which may start its period again. */
void nor_delay(unsigned us)
{
    unsigned cycles = nor_clock / 1000000;
    unsigned period = TICK_TIMER->period;
    unsigned start = TICK_TIMER->count;
    unsigned wait = us * cycles;
    if (wait > period - start) {
        while (TICK_TIMER->count > cycles) {
        }
        wait -= period - start;
        while (wait > TICK_TIMER->count) {
        }
    } else {
        while (start + wait > TICK_TIMER->count) {
        }
    }
}

void nor_enter(void)
{
    critical_enter();
    nor_clock = clk_get("sys");
    nor_active = 1;
    rom_sfc_suspend(SPI_ACCESS);
}

void nor_leave(uint8_t active)
{
    rom_sfc_resume(SPI_ACCESS);
    nor_active = active;
    local_irq_enable();
}
