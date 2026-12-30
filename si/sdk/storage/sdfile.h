#ifndef SI_SDFILE_H
#define SI_SDFILE_H

#define VFS_ENABLE     1
#define USE_SDFILE_NEW 1
#define SDFILE_STORAGE 0
#include "driver/boot.h"
#include "system/fs/sdfile.h"

extern const char sdfile_name[];

/* The low nibble of attr is the type. An address is relative to its parent
 * unless SD_ABSOLUTE is set. A nonzero index marks the last record. SI
 * uses the reserved byte (res) for erase alignment. */
enum { SD_DIRECTORY = 3, SD_TYPE_MASK = 15, SD_ABSOLUTE = 1u << 4 };

_Static_assert(sizeof(struct sdfile_file_head) == 32 &&
                   offsetof(struct sdfile_file_head, data_crc) == 2 &&
                   offsetof(struct sdfile_file_head, addr) == 4 &&
                   offsetof(struct sdfile_file_head, len) == 8 &&
                   offsetof(struct sdfile_file_head, attr) == 12 &&
                   offsetof(struct sdfile_file_head, res) == 13 &&
                   offsetof(struct sdfile_file_head, index) == 14 &&
                   offsetof(struct sdfile_file_head, name) == 16 && SDFILE_NAME_LEN == 16,
               "SDFILE directory record");
_Static_assert(sizeof(SDFILE) == 36 && offsetof(SDFILE, head) == 4, "SDFILE handle");

typedef struct {
    FlashMap map;
    const struct sdfile_file_head *app, *resources;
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
