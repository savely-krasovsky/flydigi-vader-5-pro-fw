#ifndef SI_SD_MOUNT_H
#define SI_SD_MOUNT_H

extern const char sd_root[];

unsigned sd_default_offset(unsigned index);
int sd_start(void);

#endif
