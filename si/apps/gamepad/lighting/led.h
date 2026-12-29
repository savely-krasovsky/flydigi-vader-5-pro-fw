#ifndef SI_LED_H
#define SI_LED_H

#include "kernel/interrupt.h"
#include <stdint.h>

void led_start(void);
INTERRUPT void led_irq(void);
void led_submit(void);
void led_upload(const uint8_t *data, uint16_t size);

#endif
