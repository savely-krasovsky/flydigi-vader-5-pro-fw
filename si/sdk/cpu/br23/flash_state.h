#ifndef SI_DRIVER_FLASH_STATE_H
#define SI_DRIVER_FLASH_STATE_H

#include "driver/flash.h"
#include "kernel/mutex.h"

typedef struct {
    FlashState state;
    Mutex lock;
} SpiFlash;

extern SpiFlash spi_flash;

#endif
