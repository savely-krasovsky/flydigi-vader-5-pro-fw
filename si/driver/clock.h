#ifndef SI_CLOCK_H
#define SI_CLOCK_H

/* Board frequencies in Hz before the application selects its own rate. */
typedef struct {
    unsigned crystal_hz, system_hz;
} ClockConfig;

extern const ClockConfig board_clocks;

/* The rate in Hz, or a negative value if the name is unknown. */
int clock_lookup(const char *name);
void clock_set(const char *name, unsigned hz);

#endif
