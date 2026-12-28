#ifndef SI_BLUETOOTH_FHS_H
#define SI_BLUETOOTH_FHS_H

#include <stddef.h>
#include <stdint.h>

/* The payload of a frequency hop synchronization packet: 144 bits that are sent
 * from the lowest one (Core, Vol 2, Part B, 6.5.1.4). */
typedef struct {
    uint8_t parity[4];
    uint8_t parity_lap; /* two bits of the parity, then the lower address part */
    uint8_t lap[2];
    uint8_t lap_scan;         /* two bits of the address, then the FHS_ fields */
    uint8_t upper_address[3]; /* UAP and NAP */
    uint8_t device_class[3];
    uint8_t lt_address_clock; /* three bits of LT_ADDR, then CLK27-2 */
    uint8_t clock[3];         /* its top three bits are the page scan mode */
} FhsPayload;

_Static_assert(sizeof(FhsPayload) == 18 && offsetof(FhsPayload, lap_scan) == 7 &&
                   offsetof(FhsPayload, device_class) == 11 &&
                   offsetof(FhsPayload, lt_address_clock) == 14,
               "FHS payload");

/* FhsPayload.lap_scan. The top two bits are reserved and are sent as 10. */
enum { FHS_EXTENDED_SHIFT = 2, FHS_REPETITION_SHIFT = 4, FHS_RESERVED_ONE = 1 << 7 };

#endif
