#ifndef SI_SLEEP_TIMER_H
#define SI_SLEEP_TIMER_H

#include <stdbool.h>
#include <stdint.h>

/* The two low-power timers in P3_PMU_CON4, P3_PMU_CON5 and P3_LP_CNTRD0. */
enum { TIMER_CLIENTS = 1u << 1, TIMER_SYSTEM = 1u << 2, TIMER_CLIENTS_START = 1u << 5 };

/* P3_LP_TMR0_CON and P3_LP_TMR1_CON */
enum {
    LP_TIMER_ENABLE = 1u << 0,
    LP_TIMER_INTERRUPTS = 3u << 2,
    LP_TIMER_ACK_WAKE = 1u << 4,
    LP_TIMER_WAKE = 1u << 5,
    LP_TIMER_ACK_PERIOD = 1u << 6,
    LP_TIMER_PERIOD = 1u << 7
};

/* BR23 lp_timer_hw.o exports this spelling. */
uint8_t __hw_nv_timer_is_runnig(uint8_t index);
uint32_t __hw_nv_timer_get_time(uint8_t select, uint8_t address);
uint32_t __hw_nv_timer_get_pass_time(uint8_t select);
uint32_t __hw_nv_timer_get_period(uint8_t address);
void __hw_nv_timer1_enable(void);
void __hw_nv_timer1_disable(void);

uint32_t __tus_cnt(uint32_t cycles);
uint32_t sleep_timer_remaining(void);
bool sleep_timer_set(uint8_t address, uint32_t usec);

#endif
