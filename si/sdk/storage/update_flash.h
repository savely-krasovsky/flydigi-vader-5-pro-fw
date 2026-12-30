#ifndef SI_UPDATE_FLASH_H
#define SI_UPDATE_FLASH_H

#include "storage/sdfile.h"
#include <stdbool.h>

/* Off, so nothing is printed about an update. */
extern const uint8_t log_tag_const_i_UPDATE;

void update_find_directory(void);
void update_read_alignment(void);
bool update_select_image(uint8_t *buffer, uint32_t *base, uint32_t *size);

uint32_t update_base(void);
unsigned update_read(void *data, uint32_t address, unsigned length);
void update_erase(uint32_t start, unsigned length);
unsigned update_round(unsigned length);
void update_transform(uint16_t seed, void *header, uint32_t offset);
uint16_t update_crc(uint16_t crc, const void *data, uint16_t length);
uint16_t update_header_crc(const void *body);
uint16_t update_entry_crc(const void *body);
int update_validate(const struct sdfile_file_head *entry);

#endif
