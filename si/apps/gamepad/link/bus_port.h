#ifndef SI_BUS_PORT_H
#define SI_BUS_PORT_H

#include "kernel/interrupt.h"
#include "apps/gamepad/link/wire.h"
#include "driver/gpio.h"
#include "apps/gamepad/link/bus.h"

/* Bits of port C, and the pin number of the first. */
enum {
    CHIP_SELECT_PIN = PC(2),
    CHIP_SELECT = 1u << 2,
    MOSI = 1u << 3,
    MISO = 1u << 5,
    WAKE_CHANNEL = 1u,
    PIN_MASK = 63,
    BUS_PRIORITY = 3
};

extern Frame main_rx;

void bus_finish(void);
void bus_select(void);
INTERRUPT void bus_dma_irq(void);
INTERRUPT void bus_port_irq(void);

#endif
