#ifndef SI_DRIVER_FLASH_STATE_H
#define SI_DRIVER_FLASH_STATE_H

#include "driver/flash.h"
#include "system/os/os_api.h"

typedef struct {
    FlashState state;
    OS_MUTEX lock;
} SpiFlash;

extern SpiFlash spi_flash;

#endif
