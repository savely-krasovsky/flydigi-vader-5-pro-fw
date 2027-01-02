#ifndef SI_UPDATE_TASK_H
#define SI_UPDATE_TASK_H

#include <stdint.h>

void update_task(void *arg);

extern const uint32_t directory_offsets[2];
extern const char primary_image[13];
extern const char secondary_image[14];

#endif
