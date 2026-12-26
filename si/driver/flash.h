#ifndef SI_FLASH_H
#define SI_FLASH_H

#include <stdint.h>

enum { ERASE_SECTOR = 200, ERASE_PAGE = 204 };

int flash_erase(unsigned command, uint32_t offset);

#endif
