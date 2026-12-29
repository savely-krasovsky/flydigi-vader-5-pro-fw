#ifndef SI_SYSTEM_PACING_H
#define SI_SYSTEM_PACING_H

#include <stdbool.h>
#include <stdint.h>

/* What limits the reports to the host. A report waits for delay, which
 * restarts at interval, and for the packets the controller still holds: every
 * sender counts in sent or outstanding, and the Bluetooth host takes them off
 * when the radio reports them completed. timeout ends that wait. paused stops
 * the input loop during a firmware transfer over the serial interface, and
 * pause_count is the time since its last packet. */
typedef struct {
    uint8_t interval;
    uint8_t delay;
    uint8_t pending;
    uint8_t outstanding;
    uint8_t le_outstanding;
    volatile int32_t timeout;
    volatile uint32_t completed;
    volatile uint32_t sent;
    uint8_t paused;
    uint32_t pause_count;
} PacingState;

const PacingState *pacing_state(void);
void pacing_set_completed(uint32_t value);
void pacing_set_sent(uint32_t value);
void pacing_set_pending(uint8_t value);
void pacing_set_delay(uint8_t value);
void pacing_set_interval(uint8_t value);
void pacing_set_le_outstanding(uint8_t value);
void pacing_set_outstanding(uint8_t value);
void pacing_set_pause_count(uint32_t value);
void pacing_set_paused(uint8_t value);
void pacing_set_timeout(int32_t value);

/* Count one tick down. True on the tick that ends the wait. */
bool pacing_count_delay(void);

void pacing_clear_counts(void);

#endif
