#ifndef SI_NOR_SPI_H
#define SI_NOR_SPI_H

#include <stdbool.h>
#include <stdint.h>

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
