#ifndef SI_STORAGE_UPDATER_H
#define SI_STORAGE_UPDATER_H

#include "storage/update.h"

typedef struct {
    Update *session;
    volatile uint8_t ready;
    uint8_t result;
    uint8_t status;
    uint8_t alignment;
    uint32_t directory;
    uint32_t chunks;
} Updater;

extern Updater updater;

#endif
