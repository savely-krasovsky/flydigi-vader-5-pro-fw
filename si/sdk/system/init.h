#ifndef SI_SYSTEM_INIT_H
#define SI_SYSTEM_INIT_H

int app_version_check(void);

/* The board starts its devices between platform and application initcalls. */
void board_init(void);

#endif
