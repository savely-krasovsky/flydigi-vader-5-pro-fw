#include "cpu/br23/setup.h"
#include "driver/br23.h"
#include "driver/p33.h"

void reset_source_dump(void)
{
    (void)JL_RST->SRC;
}

uint8_t power_reset_source_dump(void)
{
    /* The PMU reset path sets bit 6 before reading the cause. Its
     * other effects are unknown. Keep the low-power clock bits intact. */
    if (!(p33_rx_1byte(P3_PMU_CON1) & (1u << 7)))
        return 0;
    p33_or_1byte(P3_PMU_CON1, 1u << 6);
    return p33_rx_1byte(P3_RST_SRC);
}
