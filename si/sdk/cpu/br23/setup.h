#ifndef SI_BR23_SETUP_H
#define SI_BR23_SETUP_H

void setup_arch(void);

/* The Bluetooth controller owns the two crystal load settings. */
void radio_set_default_caps(void);

#endif
