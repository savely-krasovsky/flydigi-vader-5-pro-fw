#include "storage/file.h"

StorageFile *record_file_open(const char *path)
{
    return file_open(path, "r");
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
