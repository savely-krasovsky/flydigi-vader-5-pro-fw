#pragma code_seg(".ram_code.nor")

#include "driver/nor_bus.h"
#include "driver/nor.h"
#include "driver/nor_spi.h"
#include "driver/br23.h"
#include "driver/clock_lookup.h"
#include "system/interrupt.h"

enum { SPI_ACCESS = 1 };

static volatile uint8_t nor_active;
static unsigned nor_clock = 48000000;

/* Wait on the RTOS tick counter, including a possible period reload. */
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
    nor_clock = clock_lookup(catalog.literals.system_clock);
    nor_active = 1;
    rom_sfc_suspend(SPI_ACCESS);
}

void nor_leave(uint8_t active)
{
    rom_sfc_resume(SPI_ACCESS);
    nor_active = active;
    interrupt_unlock();
}

unsigned nor_read(void *data, uint32_t offset, unsigned length)
{
    nor_enter();
    nor_read_data(data, offset, length, false);
    nor_leave(0);
    return length;
}
