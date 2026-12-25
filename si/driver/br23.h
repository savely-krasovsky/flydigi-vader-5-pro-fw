#ifndef SI_BR23_H
#define SI_BR23_H

#include <stddef.h>
#include <stdint.h>

/* BR23 low-speed bus. Even narrow peripheral accesses use a word. */
typedef struct {
    volatile uint32_t output;
    volatile const uint32_t input;
    volatile uint32_t direction;
} Gpio;

_Static_assert(offsetof(Gpio, input) == 4 && offsetof(Gpio, direction) == 8, "BR23 GPIO");
#define GPIO_A        ((Gpio *)0x1e5000)
#define GPIO_B        ((Gpio *)0x1e5040)
#define GPIO_C        ((Gpio *)0x1e5080)
#define POWER_CONTROL (*(volatile uint32_t *)0x1e0000)

enum { RESET_CPU = 1u << 4, P3_ANA_LAT = 0xaf, R3_PR_IN = 0x8098 };
unsigned p33_read(unsigned address);
void p33_write(unsigned address, unsigned value);
void p33_reset(void);
void nvram_set_boot_state(unsigned state);

#endif
