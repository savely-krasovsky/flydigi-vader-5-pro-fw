#ifndef SI_NOR_TRANSFER_H
#define SI_NOR_TRANSFER_H

#include <stdbool.h>
#include <stdint.h>

void nor_select(uint8_t high);
void nor_wait(void);
uint8_t nor_read_lane(void);
void nor_send_byte(uint8_t value);
void nor_send_address(uint32_t offset);
uint8_t nor_receive_byte(void);
void nor_send_lane(uint8_t value);
int nor_send_lanes(const void *buffer, uint16_t length);
int nor_receive_lanes(void *buffer, uint16_t length);
int nor_read_data(void *data, uint32_t offset, uint16_t length, bool restart);

#endif
