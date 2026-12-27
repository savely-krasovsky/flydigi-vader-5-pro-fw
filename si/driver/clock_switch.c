#include "driver/clock.h"
#include "driver/clock_plan.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "driver/pll.h"
#include "reconstruction/literals.h"
#include "system/interrupt.h"
#include <string.h>

#pragma code_seg(".text.clock.switch")
void pll_apply_dividers(void)
{
    SYSTEM_DIVIDER = (SYSTEM_DIVIDER & ~0x7000u) | (source_divider & 7) << 12;
    sfc_set_rate(flash_divider);
    SYSTEM_DIVIDER = (SYSTEM_DIVIDER & ~0xffu) | (system_divider & 0xff);
    SYSTEM_DIVIDER = (SYSTEM_DIVIDER & ~0x700u) | (peripheral_divider & 7) << 8;
}

static unsigned requested_rate;

void clock_set(const char *name, unsigned hz)
{
    if (strcmp(name, literals.system_clock) || requested_rate == hz)
        return;

    for (const ClockClient *client = clock_clients;
         (uintptr_t)client < (uintptr_t)clock_clients_end; ++client)
        client->stop();
    if (pll_rate && clock_prepare(hz)) {
        critical_enter();
        CLOCK_CONTROL0 &= ~(3u << 2);
        CLOCK_CONTROL0 = (CLOCK_CONTROL0 & ~CLOCK_MAIN_SELECT) | CLOCK_MAIN_RC;
        pll_voltage();
        pll_select();
        pll_outputs_enable();
        pll_apply_dividers();
        CLOCK_CONTROL0 |= CLOCK_MAIN_SELECT;
        interrupt_unlock();
    }
    for (const ClockClient *client = clock_clients;
         (uintptr_t)client < (uintptr_t)clock_clients_end; ++client)
        client->restart();
    p33_read(P3_ANA_CON9);
    p33_read(P3_ANA_CON6);
    requested_rate = hz;
}
