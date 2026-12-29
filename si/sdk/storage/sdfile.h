#ifndef SI_SDFILE_H
#define SI_SDFILE_H

#include "driver/boot.h"
#include "storage/vfs.h"

extern const FileSystem sdfile_ops;
extern const char sdfile_name[];

enum { SD_NAME_SIZE = 16 };

/* SdEntry.flags. A start is relative to the parent unless it is absolute. */
enum { SD_DIRECTORY = 3, SD_TYPE_MASK = 15, SD_ABSOLUTE = 1u << 4 };

typedef struct SdEntry {
    uint16_t header_crc, data_crc;
    uint32_t start, size;
    uint8_t flags, alignment;
    uint16_t last;
    char name[SD_NAME_SIZE];
} SdEntry;

_Static_assert(sizeof(SdEntry) == 32 && offsetof(SdEntry, last) == 14 &&
                   offsetof(SdEntry, name) == 16,
               "SDFILE directory record");

typedef struct {
    uint32_t position;
    SdEntry entry;
} SdFile;

_Static_assert(sizeof(SdFile) == 36 && offsetof(SdFile, entry) == 4, "SDFILE handle");

typedef struct {
    FlashMap map;
    const SdEntry *app, *resources;
    uint32_t reserved[2];
} SdImage;

_Static_assert(sizeof(SdImage) == 24 && offsetof(SdImage, app) == 8 &&
                   offsetof(SdImage, resources) == 12,
               "SDFILE mapping");

/* The names of the two volumes. */
#define SD_APP       "app"
#define SD_RESOURCES "res"

extern SdImage sd_image;

#endif
