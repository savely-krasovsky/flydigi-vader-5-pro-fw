#ifndef SI_CONFIG_H
#define SI_CONFIG_H

#include "storage/router.h"
#include <stddef.h>

typedef struct {
    RecordKey key;
    uint16_t width;
    uint8_t count;
} IndexedRecord;

_Static_assert(sizeof(IndexedRecord) == 6, "indexed configuration");

typedef struct {
    uint8_t present;
    const uint8_t *data;
    uint32_t length;
} ConfigRegion;

typedef struct {
    ConfigRegion defaults, overrides;
} ConfigFiles;

_Static_assert(sizeof(ConfigRegion) == 12 && offsetof(ConfigRegion, data) == 4,
               "configuration region");
_Static_assert(sizeof(ConfigFiles) == 24 && offsetof(ConfigFiles, overrides) == 12,
               "mapped configuration files");

extern ConfigFiles config_regions;
extern const char config_path[];

int config_start(void);
int config_accept(RecordKey key);
int config_read(RecordKey key, void *data, unsigned size);
int config_read_index(RecordKey key, void *data, unsigned size, unsigned index);

#endif
