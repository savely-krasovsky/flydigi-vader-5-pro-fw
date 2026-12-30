#ifndef SI_REGULATOR_H
#define SI_REGULATOR_H

#include <stdint.h>

typedef enum { POWER_KEEP, POWER_LDO33, POWER_LDO15, POWER_DCDC15 } RegulatorMode;

/* The clocks that JL_P33->PMU_CON keeps running in standby. */
enum { KEEP_CLOCKS = 1u << 10 | 1u << 15 };

void regulator_select(RegulatorMode mode);

#endif
