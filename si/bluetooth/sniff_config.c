#include "bluetooth/sniff_window.h"

/* The linker exposes this initialized record as sniff_window. */
SniffWindow sniff_window = {.normal = {480, 160}, .low_power = {100, 140}};

void radio_sniff_configure(const SniffWindow *window)
{
    sniff_window.normal.step = window->normal.step;
    sniff_window.normal.initial = window->normal.initial;
    sniff_window.low_power.step = window->low_power.step;
    sniff_window.low_power.initial = window->low_power.initial;
    sniff_window.policy = window->policy;
}
