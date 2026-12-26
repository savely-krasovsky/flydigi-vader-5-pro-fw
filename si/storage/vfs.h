#ifndef SI_VFS_H
#define SI_VFS_H

#include "base/list.h"
#include "storage/file.h"
#include "system/device.h"
#include "system/mutex.h"
#include <stdbool.h>

typedef struct Mount Mount;
typedef struct Volume Volume;
typedef struct DirectoryScan DirectoryScan;

typedef struct {
    Device *handle;
    unsigned sector_size;
    void *context;
} VolumeDevice;

struct Volume {
    Volume *next;
    uint32_t offset, cluster_size, size;
    uint8_t attributes;
    char name[16];
    void *context;
};

struct StorageFile {
    Mount *mount;
    VolumeDevice *device;
    Volume *volume;
    void *context;
};

typedef int (*FileOpen)(StorageFile *, const char *, const char *);

/* This earlier BR23 interface has no fast read or seek entries. */
typedef struct {
    const char *name;
    int (*mount)(Mount *, unsigned);
    int (*unmount)(Mount *);
    int (*format)(VolumeDevice *, Volume *);
    int (*set_label)(Volume *, const char *);
    int (*free_space)(VolumeDevice *, Volume *, unsigned *);
    FileOpen open;
    int (*read)(StorageFile *, void *, unsigned);
    int (*write)(StorageFile *, const void *, unsigned);
    int (*seek)(StorageFile *, int, int);
    unsigned (*length)(StorageFile *);
    unsigned (*tell)(StorageFile *);
    int (*copy)(StorageFile *, StorageFile *);
    int (*get_name)(StorageFile *, char *, int);
    int (*get_path)(StorageFile *, DirectoryScan *, char *, int, bool);
    int (*close)(StorageFile *);
    int (*remove)(StorageFile *);
    int (*scan)(DirectoryScan *, const char *, unsigned);
    void (*release)(DirectoryScan *);
    int (*select)(DirectoryScan *, unsigned, StorageFile *, unsigned);
    int (*get_flags)(StorageFile *, unsigned *);
    int (*set_flags)(StorageFile *, unsigned);
    int (*attributes)(StorageFile *, FileAttributes *);
    int (*move)(StorageFile *, const char *, StorageFile *, int, int);
    int (*control)(void *, int, int);
} FileSystem;

/* The VFS registry is bounded by the linker in each image. */
extern const FileSystem file_systems[], file_systems_end[];
extern ListHead mounts;

struct Mount {
    int descriptor;
    const char *path;
    const FileSystem *fs;
    VolumeDevice device;
    Volume first;
    ListHead link;
    unsigned references;
    Mutex mutex;
    uint8_t active, volume_count;
};

_Static_assert(sizeof(StorageFile) == 16 && offsetof(StorageFile, context) == 12, "file handle");
_Static_assert(sizeof(Volume) == 40 && offsetof(Volume, name) == 17, "volume");
_Static_assert(sizeof(FileSystem) == 100 && offsetof(FileSystem, open) == 24 &&
                   offsetof(FileSystem, seek) == 36 && offsetof(FileSystem, close) == 60 &&
                   offsetof(FileSystem, attributes) == 88,
               "filesystem operations");
_Static_assert(sizeof(Mount) == 160 && offsetof(Mount, first) == 24 &&
                   offsetof(Mount, link) == 64 && offsetof(Mount, references) == 72 &&
                   offsetof(Mount, mutex) == 76 && offsetof(Mount, active) == 156,
               "mount point");

Mount *file_mount(const char *device, const char *path, const char *type, unsigned options,
                  void *argument);
int file_read(StorageFile *file, void *data, unsigned length);
void file_release(StorageFile *file);

#endif
