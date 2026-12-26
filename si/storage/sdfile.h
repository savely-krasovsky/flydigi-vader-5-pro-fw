#ifndef SI_SDFILE_H
#define SI_SDFILE_H

#include "storage/vfs.h"
#include "system/boot.h"

enum { FILE_SYSTEMS = 1 };
extern const FileSystem file_systems[FILE_SYSTEMS];
extern const char sdfile_name[];

typedef struct SdEntry {
    uint16_t header_crc, data_crc;
    uint32_t start, size;
    uint8_t flags, alignment;
    uint16_t last;
    char name[16];
} SdEntry;

_Static_assert(sizeof(SdEntry) == 32 && offsetof(SdEntry, last) == 14 &&
                   offsetof(SdEntry, name) == 16,
               "SDFILE directory record");

typedef struct {
    FlashMap map;
    const SdEntry *app, *resources;
    uint32_t reserved[2];
} SdImage;

_Static_assert(sizeof(SdImage) == 24 && offsetof(SdImage, app) == 8 &&
                   offsetof(SdImage, resources) == 12,
               "SDFILE mapping");

extern SdImage sd_image;
int sd_name_compare(const char *name, const char *pattern);
uint32_t sd_mapped_address(uint32_t offset);

#endif
