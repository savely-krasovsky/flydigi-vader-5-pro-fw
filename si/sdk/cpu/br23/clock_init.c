/* Adapt the Soundbox clock and CRC setup to the SI platform. */
#include "include/jieli_types.h"
#include <asm/clock.h>
#include <asm/power_interface.h>
#include <asm/power/p33.h>
#include "cpu/br23/clock_boot.h"
#include "driver/clock.h"
#include "driver/crc.h"
#include "kernel/fault.h"

/* BR23 uses normal modulation for both Bluetooth transports. */
const int config_btctler_single_carrier_en = 0;

void clk_voltage_init(u8 mode, u8 voltage, u8 regulator)
{
    if (mode != CLOCK_MODE_ADAPTIVE || voltage != SYSVDD_VOL_SEL_126V || regulator != PWR_LDO15)
        cpu_assert_debug();
    clock_enable_scaling();
}

int clk_early_init(u8 input, u32 crystal_hz, u32 system_hz)
{
    if (input != SYS_CLOCK_INPUT_PLL_BT_OSC || crystal_hz != board_clocks.crystal_hz ||
        system_hz != board_clocks.system_hz)
        cpu_assert_debug();
    clock_start();
    return 0;
}

int __crc16_mutex_init(void);
int __crc16_mutex_init(void)
{
    crc_start();
    return 0;
}
