#ifndef SI_SDFILE_H
#define SI_SDFILE_H

#include "storage/vfs.h"
#include "system/boot.h"

extern const FileSystem sdfile_ops;
extern const char sdfile_name[];

enum { SD_NAME_SIZE = 16, SD_DIRECTORY = 3, SD_TYPE_MASK = 15 };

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

extern SdImage sd_image;
int sd_open(StorageFile *file, const char *path, const char *mode);
const char *sd_path_component(const char *path, char *name);
int sd_name_compare(const char *name, const char *pattern);
uint32_t sd_mapped_address(uint32_t offset);

#endif
