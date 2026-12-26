#ifndef SI_LE_LENGTH_H
#define SI_LE_LENGTH_H

#include "bluetooth/le_link.h"

void le_negotiate_length(LeLink *link);
void le_length_changed(LeLink *link);

#endif
