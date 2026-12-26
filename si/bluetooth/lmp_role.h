#ifndef SI_LMP_ROLE_H
#define SI_LMP_ROLE_H

#include "bluetooth/lmp.h"

unsigned radio_slot_offset(RadioLink *link);
void lmp_role_changed(unsigned role, RadioLink *link, unsigned status);
void lmp_role_request(LmpConnection *connection);
void lmp_role_switch(LmpConnection *connection);
void lmp_resume_encryption(LmpConnection *connection);

#endif
