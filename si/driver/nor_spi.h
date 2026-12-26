#ifndef SI_NOR_SPI_H
#define SI_NOR_SPI_H

#include <stdbool.h>
#include <stdint.h>

void nor_select(bool high);
void nor_wait(void);
uint8_t nor_read_lane(void);
void nor_send_byte(uint8_t value);
void nor_send_address(uint32_t offset);
uint8_t nor_receive_byte(void);
void nor_dma(const void *data, unsigned length);
int nor_read_data(void *data, uint32_t offset, uint16_t length, bool restart);
bool nor_exit_continuous(void);
void nor_resume_continuous(void);

#endif
