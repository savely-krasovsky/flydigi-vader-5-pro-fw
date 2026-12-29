#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_device.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/fhs.h"
#include "driver/br23.h"
#include "kernel/assert.h"

enum { SYNC_PARITY_BITS = 34 };

/* Divide the extended LAP by the BR/EDR sync-word generator in GF(2).
 * Both Barker sequences differ from the PN prefix, so the leading bit
 * is always in the top six. Keep the divisor fixed and shift past zeros. */
static uint64_t sync_remainder(uint64_t remainder)
{
    const uint64_t generator = 0x585713da9ULL;
    int top = 63;
    while (!(remainder & (1ULL << top)))
        --top;
    int distance = top - SYNC_PARITY_BITS;
    uint64_t divisor = generator << distance;
    int bit = 0;
    for (;;) {
        remainder ^= divisor;
        if (bit >= distance)
            return remainder >> distance;
        for (;;) {
            remainder <<= 1;
            ++bit;
            if (remainder & (1ULL << top))
                break;
            if (bit >= distance)
                return remainder >> distance;
        }
    }
}

/* Extend the LAP with the six-bit Barker sequence and spread the
 * information and parity fields with the Bluetooth PN sequence. */
static void sync_parity(uint8_t result[5], const uint8_t network[6])
{
    enum { LAP_TOP_BIT = 1 << 23, BARKER_AFTER_ZERO = 0x2c000000, BARKER_AFTER_ONE = 0x13000000 };
    const uint64_t pn = 0x83848d96bbcc54fcULL;
    uint64_t lap = 0;
    for (unsigned i = 0; i < 3; ++i)
        lap = (lap << 8) | network[3 + i];
    uint64_t barker = (lap & LAP_TOP_BIT) == 0 ? BARKER_AFTER_ZERO : BARKER_AFTER_ONE;
    uint64_t mask = (1ULL << SYNC_PARITY_BITS) - 1;
    uint64_t word = ((lap | barker) << SYNC_PARITY_BITS) ^ (pn & ~mask);
    uint64_t code = (sync_remainder(word) ^ pn) & mask;
    for (int i = 0; i < 5; ++i) {
        result[4 - i] = code;
        code >>= 8;
    }
}

/* The controller stores addresses and parity least significant byte
 * first. The sync encoder consumes and produces network byte order. */
void radio_access_parity(uint8_t parity[5], const uint8_t address[6])
{
    const uint8_t network[6] = {address[5], address[4], address[3],
                                address[2], address[1], address[0]};
    uint8_t result[5];
    sync_parity(result, network);
    parity[0] = result[4];
    parity[1] = result[3];
    parity[2] = result[2];
    parity[3] = result[1];
    parity[4] = result[0];
}

void radio_fhs(const uint8_t address[6], uint32_t device_class, uint8_t lt_address,
               uint8_t packet[18])
{
    FhsPayload *fhs = (FhsPayload *)packet;
    uint8_t parity[5];
    radio_access_parity(parity, address);
    fhs->parity[0] = parity[0];
    fhs->parity[1] = parity[1];
    fhs->parity[2] = parity[2];
    fhs->parity[3] = parity[3];
    /* The parity has 34 bits, so the LAP begins at bit 2 of an octet. */
    fhs->parity_lap = (parity[4] & 3) | address[0] << 2;
    fhs->lap[0] = address[0] >> 6 | address[1] << 2;
    fhs->lap[1] = address[1] >> 6 | address[2] << 2;
    fhs->lap_scan = address[2] >> 6 | classic_device.response.enabled << FHS_EXTENDED_SHIFT |
                    classic_device.response.repetition << FHS_REPETITION_SHIFT | FHS_RESERVED_ONE;
    fhs->upper_address[0] = address[3];
    fhs->upper_address[1] = address[4];
    fhs->upper_address[2] = address[5];
    fhs->device_class[0] = device_class;
    fhs->device_class[1] = device_class >> 8;
    fhs->device_class[2] = device_class >> 16;
    fhs->lt_address_clock = lt_address & FRAME_LT_ADDRESS;
    /* The baseband adds the clock when it sends the packet. */
    fhs->clock[0] = 0;
    fhs->clock[1] = 0;
    fhs->clock[2] = 0;
}

/* The exchange port takes little-endian halfwords even when the host
 * supplied a byte-aligned address. */
void radio_set_address(RadioFrame *frame, const uint8_t address[6])
{
    frame->address[0] = address[0] | address[1] << 8;
    frame->address[1] = address[2] | address[3] << 8;
    frame->address[2] = address[4] | address[5] << 8;
}

void radio_set_parity(RadioFrame *frame, const uint8_t parity[5])
{
    frame->parity[0] = parity[0] | parity[1] << 8;
    frame->parity[1] = parity[2] | parity[3] << 8;
    frame->parity_high = parity[4];
}

void radio_set_format(RadioFrame *frame, uint8_t train, uint8_t procedure)
{
    radio_write_format(frame, (train << FRAME_TRAIN_SHIFT) | (procedure & FRAME_PROCEDURE_MASK));
}

void radio_tx_pointer(RadioFrame *frame, unsigned bank, const void *buffer)
{
    BR23_ASSERT((uintptr_t)buffer - BT_EXCHANGE_BASE < DMA_OFFSET_LIMIT);
    frame->tx_pointer[bank] = (uintptr_t)buffer - BT_EXCHANGE_BASE;
}

void radio_set_offset(RadioFrame *frame, int32_t offset)
{
    uint32_t mask = CLASSIC_CLOCK_WRAP - 1;
    uint32_t value = offset < 0 ? (uint32_t)offset | ~mask : (uint32_t)offset & mask;
    frame->clock_offset_low = value;
    frame->clock_offset_high = value >> 16;
}
