#ifndef SI_ROUTER_H
#define SI_ROUTER_H

#include <stdint.h>

typedef uint16_t RecordKey;

int records_start(void);
int records_read(RecordKey key, void *data, uint16_t size);
int records_write(RecordKey key, const void *data, uint16_t size);

#endif
