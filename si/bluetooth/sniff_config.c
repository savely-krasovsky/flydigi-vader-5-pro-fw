#include "bluetooth/sniff_window.h"

/* The linker exposes this initialized record as startup.window. */
SniffWindow sniff_window = {.normal = {480, 160}, .low_power = {100, 140}};

void radio_sniff_configure(const SniffWindow *window)
{
    sniff_window.normal = window->normal;
    sniff_window.low_power = window->low_power;
    sniff_window.policy = window->policy;
}
