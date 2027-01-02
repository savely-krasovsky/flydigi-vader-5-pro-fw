#ifndef SI_RADIO_SETUP_H
#define SI_RADIO_SETUP_H

#include <stddef.h>
#include <stdint.h>

/* How much wider the receive window is at the start of sniff mode and how much it
 * grows with each missed anchor, in microseconds, for each sleep clock. */
typedef struct SniffWindow {
    struct {
        uint16_t step, initial;
    } normal, low_power;
    uint8_t policy;
} SniffWindow;

_Static_assert(sizeof(SniffWindow) == 10 && offsetof(SniffWindow, low_power) == 4 &&
                   offsetof(SniffWindow, policy) == 8,
               "Sniff clock policy");

void bt_set_osc_cap(uint8_t cap_l, uint8_t cap_r);
void radio_set_max_power(void);
/* The controller copies the settings. Without a record, init uses its defaults. */
void radio_sniff_configure(const SniffWindow *window);
void radio_sniff_init(void);

#endif
