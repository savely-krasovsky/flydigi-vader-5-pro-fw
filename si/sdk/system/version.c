#include "kernel/init.h"

int app_version_check(void)
{
    for (const VersionFunction *version = lib_version_begin; version < lib_version_end; ++version)
        (*version)(1);
    return 0;
}
