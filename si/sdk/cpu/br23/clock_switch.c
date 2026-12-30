#include "driver/clock.h"
#include "driver/br23.h"
#include "driver/cpu/br23/asm/clock.h"
#include "cpu/br23/clock_plan.h"
#include "driver/p33.h"
#include "cpu/br23/pll.h"
#include "cpu/br23/sfc.h"
#include "kernel/interrupt.h"
#include <string.h>

extern const struct clock_critical_handler clock_clients[], clock_clients_end[];

void pll_apply_dividers(void)
{
    enum { CORE = 0xff, BUS_SHIFT = 8, BUS = 7, SOURCE_SHIFT = 12, SOURCE = 7 };
    JL_CLOCK->SYS_DIV = (JL_CLOCK->SYS_DIV & ~(SOURCE << SOURCE_SHIFT)) | (source_divider & SOURCE)
                                                                              << SOURCE_SHIFT;
    sfc_set_rate(flash_divider);
    JL_CLOCK->SYS_DIV = (JL_CLOCK->SYS_DIV & ~CORE) | (system_divider & CORE);
    JL_CLOCK->SYS_DIV = (JL_CLOCK->SYS_DIV & ~(BUS << BUS_SHIFT)) | (peripheral_divider & BUS)
                                                                        << BUS_SHIFT;
}

static unsigned requested_rate;

void clock_set(const char *name, unsigned hz)
{
    if (strcmp(name, "sys") != 0 || requested_rate == hz)
        return;

    for (const struct clock_critical_handler *client = clock_clients;
         (uintptr_t)client < (uintptr_t)clock_clients_end; ++client)
        client->enter();
    if (pll_rate && clock_prepare(hz)) {
        critical_enter();
        JL_CLOCK->CLK_CON0 &= ~CLOCK_TEST_SOURCE;
        JL_CLOCK->CLK_CON0 = (JL_CLOCK->CLK_CON0 & ~CLOCK_MAIN_SELECT) | CLOCK_MAIN_CRYSTAL;
        pll_voltage();
        pll_select();
        pll_outputs_enable();
        pll_apply_dividers();
        JL_CLOCK->CLK_CON0 |= CLOCK_MAIN_SELECT;
        local_irq_enable();
    }
    for (const struct clock_critical_handler *client = clock_clients;
         (uintptr_t)client < (uintptr_t)clock_clients_end; ++client)
        client->exit();
    p33_rx_1byte(P3_ANA_CON9);
    p33_rx_1byte(P3_ANA_CON6);
    requested_rate = hz;
}
