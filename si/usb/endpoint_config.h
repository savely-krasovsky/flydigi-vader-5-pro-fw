#ifndef SI_ENDPOINT_CONFIG_H
#define SI_ENDPOINT_CONFIG_H

#include "usb/endpoint.h"
#include <stdbool.h>
#include <stdint.h>

void usb_enable_tx(unsigned endpoint);
void usb_disable_tx(int endpoint);
void usb_enable_rx(unsigned endpoint);
void usb_disable_rx(int endpoint);
void usb_set_rx_bank(unsigned endpoint, const uint8_t *buffer);
/* Use EP1..4 for data endpoints. The control endpoint normally has its own setup path. */
void usb_open_endpoint(unsigned address, UsbTransfer type, bool interrupts, uint8_t *buffer);

#endif
