#ifndef SI_BLUETOOTH_FRAME_H
#define SI_BLUETOOTH_FRAME_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    volatile uint32_t tx_power, rx_gain, tx_settings, rx_settings, pll, modem;
    volatile uint16_t rssi[4];
    volatile uint32_t analog;
} RadioSettings;

/* The baseband reads and writes these descriptors concurrently with the
 * controller. Keep each register access at its native bus width. */
typedef struct {
    volatile uint16_t address[3], parity[2];
    volatile uint8_t parity_high, channel;
    volatile uint8_t mode, format;
    volatile uint8_t rx_toggle, tx_toggle;
    volatile uint16_t window;
    volatile uint16_t rx_limit;
    volatile uint8_t tx_power, tx_frequency, rssi, rx_frequency;
    volatile uint16_t tx_pointer[2], rx_pointer[2];
    /* Setup addresses the low and high halfwords separately. Once
     * active, the frame toggle indexes the same two DMA banks. */
    union {
        struct {
            volatile uint16_t link_control_low, link_control_high;
        };
        volatile uint16_t link_control[2];
    };
    union {
        struct {
            volatile uint16_t tx_header_low, tx_header_high;
        };
        volatile uint16_t tx_header[2];
    };
    union {
        struct {
            volatile uint16_t rx_status_low, rx_status_high;
        };
        volatile uint16_t rx_status[2];
    };
    union {
        struct {
            volatile uint16_t rx_header_low, rx_header_high;
        };
        volatile uint16_t rx_header[2];
    };
    volatile uint16_t clock_offset_low, clock_offset_high;
    volatile uint16_t rx_clock_low, rx_clock_high;
    volatile uint16_t bit_offset;
    volatile uint16_t rx_bit;
    volatile uint16_t key[8];
    volatile uint16_t esco_rx_status[2], lmp_rx_pointer[2];
    volatile uint16_t acl_priority, esco_priority;
    volatile uint16_t buffer_control;
    volatile uint8_t tx_control[2], rx_control[2], rx_buffer_status[2];
    volatile uint16_t tws_control, tws_word[4];
    volatile uint8_t tws_status[2];
    RadioSettings primary, secondary;
} RadioFrame;

_Static_assert(sizeof(RadioFrame) == 180 && offsetof(RadioFrame, primary) == 108 &&
                   offsetof(RadioFrame, secondary) == 144 &&
                   offsetof(RadioFrame, tx_pointer) == 24 && offsetof(RadioFrame, key) == 60 &&
                   offsetof(RadioFrame, link_control) == 32 &&
                   offsetof(RadioFrame, tx_header) == 36 &&
                   offsetof(RadioFrame, rx_clock_low) == 52 &&
                   offsetof(RadioFrame, rx_clock_high) == 54 &&
                   offsetof(RadioFrame, tx_control) == 90,
               "BR/EDR control frame");
_Static_assert(offsetof(RadioFrame, link_control_high) == 34 &&
                   offsetof(RadioFrame, tx_header_high) == 38 &&
                   offsetof(RadioFrame, rx_status_high) == 42 &&
                   offsetof(RadioFrame, rx_header_high) == 46,
               "BR/EDR control frame high bank");
_Static_assert(offsetof(RadioFrame, rx_toggle) == 14 && offsetof(RadioFrame, tx_toggle) == 15 &&
                   offsetof(RadioFrame, rx_status) == 40 && offsetof(RadioFrame, rx_header) == 44 &&
                   offsetof(RadioFrame, clock_offset_low) == 48 &&
                   offsetof(RadioFrame, clock_offset_high) == 50 &&
                   offsetof(RadioFrame, rx_bit) == 58 && offsetof(RadioFrame, rx_control) == 92 &&
                   offsetof(RadioFrame, primary.rssi[2]) == 136 &&
                   offsetof(RadioFrame, primary.rssi[3]) == 138,
               "BR/EDR receive descriptor");

/* mode: the logical transport address, the rate and the channel table. Table 0
 * holds all channels, the others belong to the AFH maps. */
enum {
    FRAME_LT_ADDRESS = 7,
    FRAME_EDR = 1 << 3,
    FRAME_TABLE_SHIFT = 6,
    FRAME_TABLE_MASK = 3 << FRAME_TABLE_SHIFT,
};

/* format: the procedure that the frame takes part in, and flags. */
enum FrameProcedure {
    FRAME_MASTER = 2,
    FRAME_SLAVE = 3,
    FRAME_PAGE = 4,
    FRAME_PAGE_SCAN = 5,
    FRAME_PAGE_REPLY = 6,
    FRAME_PAGE_SCAN_REPLY = 7,
    FRAME_INQUIRY = 8,
    FRAME_INQUIRY_SCAN = 11,
};
enum {
    FRAME_PROCEDURE_MASK = 0x1f,
    FRAME_VOICE = 1 << 5,
    FRAME_AFH = 1 << 6,
    FRAME_TRAIN_SHIFT = 7,
    FRAME_TRAIN = 1 << FRAME_TRAIN_SHIFT,
};

/* link_control: a packet type from bluetooth/packet_type.h in the low four bits, and flags. */
enum {
    /* Unknown. Pages and links set it in one of the two banks at first. A packet
     * that goes into a bank keeps it, and the factory's radio test clears it. */
    FRAME_CONTROL_BIT_4 = 1 << 4,
    /* Set in both banks while a radio test runs, except for LMP packets. */
    FRAME_TEST_DATA = 1 << 5,
    FRAME_TX_ENCRYPTION_SHIFT = 7,
    FRAME_TX_ENCRYPTION = 1 << FRAME_TX_ENCRYPTION_SHIFT,
    FRAME_EXTENDED_RESPONSE_SHIFT = 8,
    FRAME_ENABLE = 1 << 14,
    FRAME_RX_ENCRYPTION_SHIFT = 15,
    FRAME_RX_ENCRYPTION = 1 << FRAME_RX_ENCRYPTION_SHIFT,
};

/* tx_control and rx_control: the hardware sets the bit once it is done with the
 * bank, and the controller clears it to hand the bank over. */
enum { FRAME_BANK_DONE = 1 };

/* rx_status: the packet type in the low four bits, and the flags in the high byte.
 * The FRAME_RX_ values apply to the flags, the FRAME_STATUS_ values to the whole. */
enum {
    FRAME_RX_SYNC = 1 << 1,
    FRAME_RX_GOOD = 0x8f,
    /* Unknown. An ACL packet with sync but without FRAME_RX_BIT_5 does not count
     * as an error, and in a radio test one without FRAME_RX_BIT_4 keeps the link. */
    FRAME_RX_BIT_4 = 1 << 4,
    FRAME_RX_BIT_5 = 1 << 5,
    /* Unknown. Set when a page turns the frame over to a link. */
    FRAME_STATUS_BIT_4 = 1 << 4,
    FRAME_STATUS_BIT_7 = 1 << 7,
};

/* tx_header and rx_header: the payload header, with a length of ten bits. */
enum {
    FRAME_LLID_MASK = 3,
    FRAME_FLOW = 1 << 2,
    FRAME_LENGTH_SHIFT = 3,
    FRAME_LENGTH_MASK = 1023,
    /* The start of a packet without data. */
    FRAME_HEADER_EMPTY = 2,
};

/* buffer_control: only the role of the frame is known. Every new link clears
 * bit 5 and sets the low two bits. */
enum {
    FRAME_BUFFER_LOW_BITS = 3,
    FRAME_BUFFER_BIT_5 = 1 << 5,
    FRAME_BUFFER_MASTER_SHIFT = 8,
    FRAME_BUFFER_MASTER = 1 << FRAME_BUFFER_MASTER_SHIFT,
    FRAME_BUFFER_ROLE_MASK = 15 << FRAME_BUFFER_MASTER_SHIFT,
};

/* Positions inside a slot are in microseconds, which is one bit at the basic rate. */
enum {
    FRAME_BIT_MASK = 1023,
    FRAME_WINDOW_MASK = 4095,
    /* All three scans set it. What it does to the window is not known. */
    FRAME_WINDOW_SCAN = 1 << 15,
    /* rx_bit counts the slots since the last packet in its top three bits. */
    FRAME_RX_SLOTS_SHIFT = 13,
};

static inline unsigned frame_packet_type(unsigned status)
{
    return status & 15;
}

static inline unsigned frame_flags(unsigned status)
{
    return status >> 8;
}

static inline unsigned frame_payload_llid(unsigned header)
{
    return header & FRAME_LLID_MASK;
}

static inline unsigned frame_payload_length(unsigned header)
{
    return (header >> FRAME_LENGTH_SHIFT) & FRAME_LENGTH_MASK;
}

static inline __attribute__((always_inline)) unsigned frame_half_window(const RadioFrame *frame)
{
    return (frame->window & FRAME_WINDOW_MASK) >> 1;
}

#endif
