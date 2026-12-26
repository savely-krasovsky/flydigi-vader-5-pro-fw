#include "bluetooth/access_code.h"
#include "bluetooth/classic_device.h"
#include "driver/br23.h"
#include "system/fault.h"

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
    const uint64_t pn = 0x83848d96bbcc54fcULL;
    uint64_t lap = 0;
    for (unsigned i = 0; i < 3; ++i)
        lap = (lap << 8) | network[3 + i];
    uint64_t barker = (lap & (1 << 23)) == 0 ? 0x2c000000 : 0x13000000;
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

/* Frequency hop synchronization payload. The baseband adds the clock
 * on transmission. Only the low three bits of LT_ADDR are on the air. */
void radio_fhs(const uint8_t address[6], uint32_t device_class, uint8_t lt_address,
               uint8_t packet[18])
{
    uint8_t parity[5];
    radio_access_parity(parity, address);
    packet[0] = parity[0];
    packet[1] = parity[1];
    packet[2] = parity[2];
    packet[3] = parity[3];
    packet[4] = (parity[4] & 3) | address[0] << 2;
    packet[5] = address[0] >> 6 | address[1] << 2;
    packet[6] = address[1] >> 6 | address[2] << 2;
    packet[7] = address[2] >> 6 | classic_device.response.enabled << 2 |
                classic_device.response.repetition << 4 | 0x80;
    packet[8] = address[3];
    packet[9] = address[4];
    packet[10] = address[5];
    packet[11] = device_class;
    packet[12] = device_class >> 8;
    packet[13] = device_class >> 16;
    packet[14] = lt_address & 7;
    packet[15] = 0;
    packet[16] = 0;
    packet[17] = 0;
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

void radio_set_format(RadioFrame *frame, uint8_t train, uint8_t format)
{
    frame->format = (frame->format & 0x60) | (train << 7) | (format & 0x1f);
}

void radio_set_offset(RadioFrame *frame, int32_t offset)
{
    uint32_t mask = (1u << 27) - 1;
    uint32_t value = offset < 0 ? (uint32_t)offset | ~mask : (uint32_t)offset & mask;
    frame->clock_offset_low = value;
    frame->clock_offset_high = value >> 16;
}

void radio_tx_pointer(RadioFrame *frame, unsigned bank, const void *buffer)
{
    if ((uintptr_t)buffer - BT_EXCHANGE_BASE >= 0x7fff) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    frame->tx_pointer[bank] = (uintptr_t)buffer - BT_EXCHANGE_BASE;
}
