#ifndef SI_BTCONTROLLER_MODULES_H
#define SI_BTCONTROLLER_MODULES_H

enum { BT_MODULE_CLASSIC = 1, BT_MODULE_LE = 2 };

/* The application supplies this mask to the BR23 controller archive. */
extern const int config_btctler_modules;

#endif
