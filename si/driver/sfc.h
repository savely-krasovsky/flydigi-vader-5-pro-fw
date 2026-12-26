#ifndef SI_SFC_H
#define SI_SFC_H

#include <stdint.h>

typedef struct {
    uint8_t digital, digital_high, pullup, pulldown, high_drive, drive, direction;
} FlashPins;

_Static_assert(sizeof(FlashPins) == 7, "retained flash pins");

enum { SFC_ENABLE = 1 };
unsigned flash_route(void);
void sfc_stop(void);
void sfc_set_rate(uint8_t divider);
void sfc_suspend(void);
void sfc_resume(void);
void sfc_prepare_rom(void);

#endif
