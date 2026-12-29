#ifndef SI_SYSTEM_MODE_STATE_H
#define SI_SYSTEM_MODE_STATE_H

#include <stdint.h>

typedef enum {
    MODE_XINPUT = 10,
    MODE_HID = 11,
    MODE_USB_COMPOSITE = 12,
    MODE_FIXED_CLOCK = 15,
    MODE_SWITCH = 18,
    MODE_BLUETOOTH,
    MODE_FLASHPLAY
} ControllerMode;

/* The stored mode, profile and stick calibration share a signature. */
enum { MODE_SIGNATURE = 0x53 };

/* ModeState.request */
enum { INCOMING_CONNECTION = 1, OUTGOING_CONNECTION = 17 };
/* ModeState.flags */
enum { CONNECT_REQUEST = 1u << 16 };

/* The mode the controller is in. The applications in apps/gamepad/ change it, and so
 * does the USB port, which knows a Switch by the length of the descriptor it
 * asks for: hold is set from the short request until the next one. The
 * Bluetooth host and the input service leave requests: request and flags say
 * which connection to make, and pending holds a change of mode until the user
 * task or the application acts on it. */
typedef struct {
    volatile uint8_t mode;
    uint8_t request;
    uint8_t hold;
    uint32_t flags;
    volatile uint32_t pending;
} ModeState;

const ModeState *mode_state(void);
void mode_state_set_flags(uint32_t value);
void mode_state_set_request(uint8_t value);
void mode_state_set_pending(uint32_t value);
void mode_state_set_mode(uint8_t value);
void mode_state_set_hold(uint8_t value);

#endif
