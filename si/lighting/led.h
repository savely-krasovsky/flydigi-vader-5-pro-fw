#ifndef SI_LED_H
#define SI_LED_H

#include <stdint.h>

void led_start(void);
void led_submit(void);
void led_upload(const uint8_t *data, uint16_t size);

#endif
