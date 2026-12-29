#ifndef SI_BR23_GPIO_H
#define SI_BR23_GPIO_H

/* Port D ends at PD7. The five RTC pads follow it in the BR23 pin map. */
enum {
    IO_GROUP_NUM = 16,
    IO_PORTA_00 = 0,
    IO_PORTB_00 = IO_GROUP_NUM,
    IO_PORTC_00 = 2 * IO_GROUP_NUM,
    IO_PORTD_00 = 3 * IO_GROUP_NUM,
    IO_PORT_PR_00 = IO_PORTD_00 + 8,
    IO_PORT_DP = IO_PORT_PR_00 + 5,
    IO_PORT_DM,
    IO_LDOIN_DET,
    IO_LVCMP_DET
};

#endif
