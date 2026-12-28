#ifndef SI_IRQ_H
#define SI_IRQ_H

#include "kernel/interrupt.h"

INTERRUPT void usb_irq(void);

void usb_request_reset(void);

#endif
