#ifndef SI_CLOCK_H
#define SI_CLOCK_H

extern const char system_clock[];
int clock_rate(const char *name);
void clock_start(void);
void clock_read_status(void);
void clock_set(const char *name, unsigned hz);

#endif
