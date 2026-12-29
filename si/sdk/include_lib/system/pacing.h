#ifndef SI_SYSTEM_PACING_H
#define SI_SYSTEM_PACING_H

#include <stdint.h>

/* Senders count packets handed to the controller. The host updates these
 * counters on completion events for the Classic and LE handles. */
typedef struct {
    uint8_t outstanding;
    uint8_t le_outstanding;
    volatile uint32_t completed;
    volatile uint32_t sent;
} PacingState;

const PacingState *pacing_state(void);
void pacing_set_completed(uint32_t value);
void pacing_set_sent(uint32_t value);
void pacing_set_le_outstanding(uint8_t value);
void pacing_set_outstanding(uint8_t value);

void pacing_clear_counts(void);

#endif
