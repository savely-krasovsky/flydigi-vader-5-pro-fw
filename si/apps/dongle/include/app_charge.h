#ifndef SI_GAMEPAD_APP_CHARGE_H
#define SI_GAMEPAD_APP_CHARGE_H

#include "driver/charger.h"

bool charger_input_present(void);
bool charger_active(void);
void app_charge_event(ChargeEvent code);

#endif
