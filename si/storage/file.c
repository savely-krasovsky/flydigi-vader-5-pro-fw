#include "storage/file.h"

static const char read_mode[] = "r";

StorageFile *record_file_open(const char *path)
{
    return file_open(path, read_mode);
}

void record_file_close(StorageFile *file)
{
    if (file)
        file_close(file);
}

bool record_file_attributes(const char *path, FileAttributes *info)
{
    StorageFile *file = record_file_open(path);
    if (!file)
        return false;
    file_attributes(file, info);
    record_file_close(file);
    return true;
}
