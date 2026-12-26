#ifndef SI_NOR_SPI_H
#define SI_NOR_SPI_H

#include <stdbool.h>
#include <stdint.h>

enum {
    NOR_SINGLE,
    NOR_FAST,
    NOR_DUAL_OUTPUT,
    NOR_QUAD_OUTPUT,
    NOR_DUAL_IO,
    NOR_QUAD_IO,
    NOR_DUAL_CONTINUOUS,
    NOR_QUAD_CONTINUOUS
};

void nor_select(uint8_t high);
void nor_select_delay(volatile uint32_t ticks);
void nor_cache_prime(void);
void nor_wait(void);
uint8_t nor_read_lane(void);
void nor_send_byte(uint8_t value);
void nor_send_address(uint32_t offset);
uint8_t nor_receive_byte(void);
void nor_send_lane(uint8_t value);
int nor_send_lanes(const void *buffer, uint16_t length);
int nor_receive_lanes(void *buffer, uint16_t length);
void nor_dma(const void *data, unsigned length);
int nor_read_data(void *data, uint32_t offset, uint16_t length, bool restart);
bool nor_exit_continuous(void);
void nor_resume_continuous(void);
void nor_write_enable(void);
void nor_wait_ready(void);

static inline bool nor_status_busy(void)
{
    nor_select(false);
    nor_send_byte(0x05);
    uint8_t status = nor_receive_byte();
    nor_select(true);
    return status & 1;
}

#endif
