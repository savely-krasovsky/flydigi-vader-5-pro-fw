#ifndef SI_USB_MASS_H
#define SI_USB_MASS_H

#include "usb/device.h"
#include <stdbool.h>
#include <stdint.h>

typedef void (*MassNotify)(UsbDevice *device);

enum { MASS_COMMAND = 0x81, MASS_STOP = 0x82 };

int mass_start(void);
int mass_stop(void);
void mass_wake(UsbDevice *device);
bool mass_launch(void);
void mass_stop_worker(void);
int mass_shutdown(void);
void mass_task(void *arg);
unsigned mass_notify(MassNotify notify);
unsigned mass_configure(unsigned port, uint8_t *output, unsigned *interface);
unsigned mass_setup(UsbDevice *device, UsbRequest *request);
void mass_reset(UsbDevice *device, unsigned interface);
void mass_receive(UsbDevice *device, unsigned endpoint);

void mass_lock_destroy(void);

#endif
