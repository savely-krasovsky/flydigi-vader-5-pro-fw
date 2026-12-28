#ifndef SI_SD_PATH_H
#define SI_SD_PATH_H

#include "storage/vfs.h"
#include <stdint.h>

int sd_open(StorageFile *file, const char *path, const char *mode);
const char *sd_path_component(const char *path, char *name);
int sd_name_compare(const char *name, const char *pattern);
uint32_t sd_mapped_address(uint32_t offset);

#endif
