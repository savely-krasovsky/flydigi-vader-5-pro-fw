#ifndef SI_FILE_H
#define SI_FILE_H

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

/* The origins of fseek(). */
enum { SEEK_START = 0, SEEK_CURRENT = 1, SEEK_END = 2 };

enum { FILE_IS_DIRECTORY = 1u << 2 };

/* The flash that holds an address of FileAttributes.start. Defined by the file
 * system in sdfile.c. */
uint32_t sdfile_cpu_addr2flash_addr(uint32_t address);

StorageFile *fopen(const char *path, const char *mode);
int fget_attrs(StorageFile *file, FileAttributes *attributes);
int fclose(StorageFile *file);
int fseek(StorageFile *file, int offset, int origin);
int fwrite(StorageFile *file, void *data, unsigned length);

void file_release(StorageFile *file);

#endif
