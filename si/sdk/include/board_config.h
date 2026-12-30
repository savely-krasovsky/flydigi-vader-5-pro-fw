#ifndef SI_BR23_BOARD_CONFIG_H
#define SI_BR23_BOARD_CONFIG_H

#include "driver/clock.h"

#define TCFG_CLOCK_MODE         CLOCK_MODE_ADAPTIVE
#define TCFG_CLOCK_SYS_SRC      SYS_CLOCK_INPUT_PLL_BT_OSC
#define TCFG_CLOCK_OSC_HZ       board_clocks.crystal_hz
#define TCFG_CLOCK_SYS_HZ       board_clocks.system_hz
#define TCFG_LOWPOWER_POWER_SEL PWR_LDO15

#endif
