#ifndef SI_NOR_SPI_H
#define SI_NOR_SPI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

_Static_assert(offsetof(JL_SPI_TypeDef, ADR) == 12 && offsetof(JL_SPI_TypeDef, CNT) == 16,
               "BR23 SPI DMA");

enum {
    SPI_BIDIRECTIONAL = 1u << 3,
    SPI_WIDTH_MASK = 3u << 10,
    SPI_READ = 1u << 12,
    SPI_CLEAR = 1u << 14,
    SPI_PENDING = 1u << 15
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
