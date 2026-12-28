#ifndef SI_SYSTEM_CONNECTION_H
#define SI_SYSTEM_CONNECTION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Unlike the byte-sized Classic handle the LE handle can be passed as
 * a two-byte aggregate to the controller command interface. */
typedef struct {
    uint16_t value;
} LeHandle;

_Static_assert(sizeof(LeHandle) == 2 && offsetof(LeHandle, value) == 0, "LE handle ABI");

/* ConnectionState.retry_phase and retry_action */
enum { RETRY_CONNECT = 1, RETRY_PAGE = 2, RETRY_WAIT = 3 };

/* The wireless connection. The Bluetooth host sets the handles and what is
 * ready as the channels open and close. Every other part reads these to decide
 * where a report goes. wired_requested, link_pending, reconnect, wake_delay and
 * the retry fields are requests and timers between the host and the
 * applications in control/, which start, retry and end connections. */
typedef struct {
    uint8_t handle;
    LeHandle le_handle;
    volatile uint8_t peer;
    uint8_t interrupt_state;
    uint8_t incoming;
    volatile uint8_t control_ready;
    volatile uint8_t disconnect_pending;
    uint8_t hid_ready;
    uint8_t wireless_ready;
    volatile uint8_t wireless_selected;
    volatile uint8_t wired_requested;
    uint8_t link_pending;
    uint8_t connect_enabled;
    uint16_t connect_delay;
    uint8_t reconnect;
    uint16_t reconnect_time;
    uint8_t retry_phase;
    volatile uint8_t retry_action;
    volatile uint8_t retry_delay;
    uint16_t retry_ticks;
    volatile uint16_t wake_delay;
} ConnectionState;

const ConnectionState *connection_state(void);
void connection_set_wireless_ready(uint8_t value);
void connection_set_peer(uint8_t value);
void connection_set_disconnect_pending(uint8_t value);
void connection_set_hid_ready(uint8_t value);
void connection_set_handle(uint8_t value);
void connection_set_interrupt_state(uint8_t value);
void connection_set_wired_requested(uint8_t value);
void connection_set_retry_action(uint8_t value);
void connection_set_retry_delay(uint8_t value);
void connection_set_retry_phase(uint8_t value);
void connection_set_wireless_selected(uint8_t value);
void connection_set_retry_ticks(uint16_t value);
void connection_set_connect_delay(uint16_t value);
void connection_set_reconnect(uint8_t value);
void connection_set_incoming(uint8_t value);
void connection_set_connect_enabled(uint8_t value);
void connection_set_link_pending(uint8_t value);
void connection_set_reconnect_time(uint16_t value);
void connection_set_control_ready(uint8_t value);
void connection_set_wake_delay(uint16_t value);
void connection_set_le_handle(LeHandle value);

/* Count one tick down. True on the tick that ends the wait. */
bool connection_count_retry(void);

/* Count one tick down. True on the tick that ends the wait. */
bool connection_count_connect(void);

#endif
