#ifndef SI_CLOCK_H
#define SI_CLOCK_H

void clock_start(void);
void clock_read_status(void);
void clock_set(const char *name, unsigned hz);

void clock_enable_scaling(void);

#endif
