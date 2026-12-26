#ifndef SI_UPDATE_FLASH_H
#define SI_UPDATE_FLASH_H

#include "storage/sdfile.h"

enum { UPDATE_PAGE = 256, UPDATE_SECTOR = 4096, UPDATE_BLOCK = 65536 };

uint32_t update_base(void);
unsigned update_read(void *data, uint32_t address, unsigned length);
void update_erase(uint32_t address, unsigned length);
unsigned update_round(unsigned length);
void update_transform(uint16_t seed, void *header, uint32_t offset);
uint16_t update_crc(uint16_t crc, const void *data, uint16_t length);
uint16_t update_header_crc(const void *body);
uint16_t update_entry_crc(const void *body);
int update_validate(const SdEntry *entry);

#endif
