#ifndef SI_VFS_H
#define SI_VFS_H

#define VFS_ENABLE     1
#define USE_SDFILE_NEW 1
#define SDFILE_STORAGE 0
#include "base/jieli.h"
#include <system/os/os_api.h>
#include <system/fs/fs.h>

extern struct vfs_operations vfs_ops_begin[], vfs_ops_end[];
extern struct list_head mounts;

_Static_assert(sizeof(struct vfs_attr) == 28 && offsetof(struct vfs_attr, sclust) == 8,
               "mapped file attributes");
_Static_assert(sizeof(FILE) == 16 && offsetof(FILE, private_data) == 12, "file handle");
_Static_assert(sizeof(struct vfs_partition) == 40 && offsetof(struct vfs_partition, dir) == 17,
               "volume");
_Static_assert(sizeof(struct vfs_operations) == 100 &&
                   offsetof(struct vfs_operations, fopen) == 24 &&
                   offsetof(struct vfs_operations, fseek) == 36 &&
                   offsetof(struct vfs_operations, fclose) == 60 &&
                   offsetof(struct vfs_operations, fget_attrs) == 88,
               "filesystem operations");
_Static_assert(sizeof(struct imount) == 160 && offsetof(struct imount, part) == 24 &&
                   offsetof(struct imount, entry) == 64 && offsetof(struct imount, ref) == 72 &&
                   offsetof(struct imount, mutex) == 76 &&
                   offsetof(struct imount, avaliable) == 156,
               "mount point");

#endif
