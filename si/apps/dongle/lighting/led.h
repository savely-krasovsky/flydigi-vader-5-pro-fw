#ifndef SI_LED_H
#define SI_LED_H

#include "kernel/interrupt.h"
#include "lighting/patterns.h"
#include <stdint.h>

void led_start(void);
INTERRUPT void led_irq(void);
/* Send the colours that the strip has. */
void led_submit(void);
/* Put a frame on the strip and send it. */
void led_show(const Color frame[LED_COUNT]);
void led_upload(const uint8_t *data, uint16_t size);

#endif
