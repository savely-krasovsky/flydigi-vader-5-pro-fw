#ifndef SI_GPIO_H
#define SI_GPIO_H

#include "driver/br23.h"
#include "driver/cpu/br23/asm/gpio.h"
#include <stdbool.h>

enum { PINS_PER_PORT = IO_GROUP_NUM };

#define PA(pin) (IO_PORTA_00 + (pin))
#define PB(pin) (IO_PORTB_00 + (pin))
#define PC(pin) (IO_PORTC_00 + (pin))
#define PD(pin) (IO_PORTD_00 + (pin))

/* The RTC pins between PD7 and USB D+ use P33 instead. */
enum { FIRST_RTC_PIN = IO_PORT_PR_00, USB_DP = IO_PORT_DP, USB_DM = IO_PORT_DM };

_Static_assert(offsetof(JL_PORT_FLASH_TypeDef, PU) == 16 &&
                   offsetof(JL_PORT_FLASH_TypeDef, PD) == 20,
               "BR23 pulls");
_Static_assert(offsetof(JL_PORT_FLASH_TypeDef, IN) == 4 &&
                   offsetof(JL_PORT_FLASH_TypeDef, DIR) == 8,
               "BR23 GPIO");
_Static_assert(PINS_PER_PORT == 16 && PA(0) == 0 && PB(0) == 16 && PC(0) == 32 && PD(0) == 48,
               "BR23 GPIO banks");
_Static_assert(FIRST_RTC_PIN == 56 && USB_DP == 61 && USB_DM == 62, "BR23 RTC and USB pads");

void gpio_start(void);
void gpio_direction(unsigned pin, bool input);
void gpio_input(unsigned pin);

#endif
