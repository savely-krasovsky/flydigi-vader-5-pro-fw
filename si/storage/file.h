#ifndef SI_FILE_H
#define SI_FILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct StorageFile StorageFile;

typedef struct {
    uint8_t flags;
    uint32_t size;
    const uint8_t *start;
    uint8_t timestamps[16];
} FileAttributes;

_Static_assert(sizeof(FileAttributes) == 28 && offsetof(FileAttributes, start) == 8,
               "mapped file attributes");

StorageFile *file_open(const char *path, const char *mode);
void file_attributes(StorageFile *file, FileAttributes *attributes);
int file_close(StorageFile *file);
int file_seek(StorageFile *file, int offset, int origin);
int file_write(StorageFile *file, const void *data, unsigned length);
uint32_t file_flash_offset(const void *address);

StorageFile *record_file_open(const char *path);
void record_file_close(StorageFile *file);
bool record_file_attributes(const char *path, FileAttributes *info);

#endif
