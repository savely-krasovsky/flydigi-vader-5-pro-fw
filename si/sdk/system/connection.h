#ifndef SI_SYSTEM_CONNECTION_H
#define SI_SYSTEM_CONNECTION_H

#include <stddef.h>
#include <stdint.h>

/* The controller commands take it as a struct of two bytes. */
typedef struct {
    uint16_t value;
} LeHandle;

_Static_assert(sizeof(LeHandle) == 2 && offsetof(LeHandle, value) == 0, "LE handle ABI");

/* The host supplies the handles and channel status. The application can
 * request advertising on the next LE initialization through reconnect. */
typedef struct {
    uint8_t handle;
    LeHandle le_handle;
    volatile uint8_t peer;
    uint8_t interrupt_state;
    uint8_t incoming;
    volatile uint8_t control_ready;
    volatile uint8_t disconnect_pending;
    uint8_t hid_ready;
    uint8_t reconnect;
} ConnectionState;

const ConnectionState *connection_state(void);
void connection_set_peer(uint8_t value);
void connection_set_disconnect_pending(uint8_t value);
void connection_set_hid_ready(uint8_t value);
void connection_set_handle(uint8_t value);
void connection_set_interrupt_state(uint8_t value);
void connection_set_reconnect(uint8_t value);
void connection_set_incoming(uint8_t value);
void connection_set_control_ready(uint8_t value);
void connection_set_le_handle(LeHandle value);

#endif
