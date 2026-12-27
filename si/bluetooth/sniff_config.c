#include "bluetooth/sniff_window.h"
#include "reconstruction/startup.h"

/* The linker exposes this initialized record as startup.window. */
SniffWindow sniff_window = {.normal = {480, 160}, .low_power = {100, 140}};

void radio_sniff_configure(const SniffWindow *window)
{
    startup.window.normal.step = window->normal.step;
    startup.window.normal.initial = window->normal.initial;
    startup.window.low_power.step = window->low_power.step;
    startup.window.low_power.initial = window->low_power.initial;
    startup.window.policy = window->policy;
}
