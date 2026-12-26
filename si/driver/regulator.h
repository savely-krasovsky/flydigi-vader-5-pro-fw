#ifndef SI_REGULATOR_H
#define SI_REGULATOR_H

#include <stdint.h>

typedef enum { POWER_KEEP, POWER_LDO33, POWER_LDO15, POWER_DCDC15 } RegulatorMode;

enum { LDO13_ENABLE = 1u << 2, KEEP_CLOCKS = 0x8400 };

void regulator_select(RegulatorMode mode);

void regulator_suspend(void);
void regulator_resume(void);

#endif
