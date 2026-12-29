#ifndef SI_BLUETOOTH_TRANSPORT_H
#define SI_BLUETOOTH_TRANSPORT_H

#include "include_lib/btstack/hci.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t event, length;
    uint8_t parameters[256];
} HciEvent;

_Static_assert(sizeof(HciEvent) == 258 && offsetof(HciEvent, parameters) == 2, "HCI event packet");

void transport_send(unsigned type, const uint8_t *data, unsigned size);
void hci_event(unsigned event, const char *format, ...);
void lmp_emit_event(unsigned event, const char *format, ...);
void hci_command_complete(unsigned opcode, const char *format, ...);

void mode_change(unsigned mode, unsigned handle, unsigned interval);

#endif
