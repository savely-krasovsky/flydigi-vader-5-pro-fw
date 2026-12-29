#ifndef SI_SCAN_RETRY_H
#define SI_SCAN_RETRY_H

#include <stdbool.h>
#include <stdint.h>

enum { RETRY_MS = 50 };

typedef struct {
    uint32_t mode, timer;
} ScanRequest;

extern ScanRequest pending_page_scan, pending_inquiry_scan;
bool lmp_detach_idle(void);
void begin_page_scan(void *argument);
void begin_inquiry_scan(void *argument);

#endif
