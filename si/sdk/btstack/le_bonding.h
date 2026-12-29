#ifndef SI_BLUETOOTH_LE_BONDING_H
#define SI_BLUETOOTH_LE_BONDING_H

/* Take the keys of the saved peer that the address of the new link belongs to. */
void le_bonding_select(void);
/* Give the central the keys of this device, in the third phase of pairing. */
void le_bonding_distribute(void);

#endif
