#ifndef SI_REGULATOR_H
#define SI_REGULATOR_H

#include <stdint.h>

extern uint8_t charger_control;

void regulator_suspend(void);
void regulator_resume(void);

#endif
