#ifndef SI_GAMEPAD_REPORT_TIMING_H
#define SI_GAMEPAD_REPORT_TIMING_H

#include <stdbool.h>
#include <stdint.h>

/* The report loop waits for the next interval or an ACL timeout.
 * A serial update pauses input until the user task sees enough quiet ticks. */
typedef struct {
    uint8_t interval;
    uint8_t delay;
    uint8_t pending;
    uint8_t paused;
    volatile int32_t timeout;
    uint32_t pause_count;
} ReportTiming;

const ReportTiming *report_timing(void);
void report_set_interval(uint8_t value);
void report_set_delay(uint8_t value);
void report_set_pending(uint8_t value);
void report_set_paused(uint8_t value);
void report_set_timeout(int32_t value);
void report_set_pause_count(uint32_t value);

/* True on the tick that ends a nonzero wait. */
bool report_count_delay(void);

#endif
