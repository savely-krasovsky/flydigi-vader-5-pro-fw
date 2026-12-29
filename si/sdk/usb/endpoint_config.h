#ifndef SI_ENDPOINT_CONFIG_H
#define SI_ENDPOINT_CONFIG_H

#include "usb/endpoint.h"
#include <stdbool.h>
#include <stdint.h>

void usb_assign_rx(unsigned port, unsigned endpoint, uint8_t *buffer);
uint8_t *usb_take_rx(unsigned endpoint);
/* Use EP1..4 for data endpoints. The control endpoint normally has its own setup path. */
void usb_open_endpoint(unsigned address, UsbTransfer type, bool interrupts, uint8_t *buffer);

#endif
