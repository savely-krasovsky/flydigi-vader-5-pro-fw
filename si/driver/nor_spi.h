#ifndef SI_NOR_SPI_H
#define SI_NOR_SPI_H

#include "driver/nor_transfer.h"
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

void nor_select_delay(volatile uint32_t ticks);
void nor_cache_prime(void);
void nor_dma(const void *data, unsigned length);
bool nor_exit_continuous(void);
void nor_resume_continuous(void);
void nor_write_enable(void);
bool nor_status_busy(void);
void nor_wait_ready(void);
int nor_program(const void *data, uint32_t offset, unsigned length, int dma);

#endif
