#ifndef SI_ADDRESS_H
#define SI_ADDRESS_H

#include "storage/router.h"

typedef struct {
    RecordKey key;
    uint16_t length;
} AddressSlot;

_Static_assert(sizeof(AddressSlot) == 4, "address slot");

extern const AddressSlot address_slots[];
extern const char address_path[];

int address_start(void);
int address_accept(RecordKey key);
int address_read(RecordKey key, void *data, unsigned size);
int address_write(RecordKey key, const void *data, unsigned size);

#endif
