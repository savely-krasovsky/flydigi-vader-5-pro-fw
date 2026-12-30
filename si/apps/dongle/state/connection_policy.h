#ifndef SI_GAMEPAD_CONNECTION_POLICY_H
#define SI_GAMEPAD_CONNECTION_POLICY_H

#include <stdbool.h>
#include <stdint.h>

/* ConnectionPolicy.retry_phase and retry_action */
enum { RETRY_CONNECT = 1, RETRY_PAGE = 2, RETRY_WAIT = 3 };

/* The gamepad selects USB or wireless and schedules the next page or
 * connection attempt. The user task and the Bluetooth task count down
 * different timers. */
typedef struct {
    uint8_t wireless_ready;
    volatile uint8_t wireless_selected;
    volatile uint8_t wired_requested;
    uint8_t link_pending;
    uint8_t connect_enabled;
    uint8_t retry_phase;
    volatile uint8_t retry_action;
    volatile uint8_t retry_delay;
    uint16_t connect_delay;
    uint16_t reconnect_time;
    uint16_t retry_ticks;
    volatile uint16_t wake_delay;
} ConnectionPolicy;

const ConnectionPolicy *connection_policy(void);
void policy_set_wireless_ready(uint8_t value);
void policy_set_wireless_selected(uint8_t value);
void policy_set_wired_requested(uint8_t value);
void policy_set_link_pending(uint8_t value);
void policy_set_connect_enabled(uint8_t value);
void policy_set_retry_phase(uint8_t value);
void policy_set_retry_action(uint8_t value);
void policy_set_retry_delay(uint8_t value);
void policy_set_connect_delay(uint16_t value);
void policy_set_reconnect_time(uint16_t value);
void policy_set_retry_ticks(uint16_t value);
void policy_set_wake_delay(uint16_t value);

/* True on the tick that ends a nonzero wait. */
bool policy_count_retry(void);
bool policy_count_connect(void);

#endif
