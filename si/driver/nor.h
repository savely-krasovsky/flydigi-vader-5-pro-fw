#ifndef SI_NOR_H
#define SI_NOR_H

#include <stdbool.h>
#include <stdint.h>

void nor_read_id(void);
void nor_invalidate(uint32_t offset, unsigned length);
unsigned nor_read(void *data, uint32_t offset, unsigned length);
int nor_program(const void *data, uint32_t offset, unsigned length, int dma);
int nor_erase(unsigned command, uint32_t offset);

void nor_sleep(void);
void nor_wake(void);

/* These three commands require the caller to hold the NOR port. */
bool nor_busy(void);
void nor_resume(void);
void nor_suspend(void);

#endif
