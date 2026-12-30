#ifndef SI_P33_BUS_H
#define SI_P33_BUS_H

#include "driver/br23.h"
#include "kernel/interrupt.h"
#include <stdint.h>

enum {
    P33_RTC_ADDRESS = 1u << 15,
    P33_SELECT = 1u << 0,
    P33_RTC = 1u << 8,
    P33_WRITE = 0,
    P33_SET = 0x20,
    P33_MASK = 0x40,
    P33_READ = 0x80
};

uint8_t p33_transfer(uint8_t value);

/* A transaction starts with the operation and ten bits of the register.
 * Bit 15 of the address selects the bank of the RTC. Between P33_BEGIN and
 * P33_END the caller owns one level of the IRQ mask. */
#define P33_BEGIN(address, operation)                                                              \
    do {                                                                                           \
        uint16_t reg_address = (address);                                                          \
        local_irq_disable();                                                                       \
        unsigned select = P33_SELECT;                                                              \
        if (reg_address & P33_RTC_ADDRESS)                                                         \
            select |= P33_RTC;                                                                     \
        else                                                                                       \
            P33->control &= ~P33_RTC;                                                              \
        P33->control |= select;                                                                    \
        p33_transfer((operation) | ((reg_address >> 8) & 3));                                      \
        p33_transfer(reg_address);                                                                 \
    } while (0)

#define P33_END()                                                                                  \
    do {                                                                                           \
        P33->control &= ~(P33_SELECT | P33_RTC);                                                   \
        local_irq_enable();                                                                        \
    } while (0)

/* PMU timer words are shifted most significant byte first.
 * The entire word belongs to the selected register transaction. */
#define P33_READ_WORD(word)                                                                        \
    do {                                                                                           \
        (word) = (uint32_t)p33_transfer(0) << 24;                                                  \
        (word) |= (uint32_t)p33_transfer(0) << 16;                                                 \
        (word) |= (uint32_t)p33_transfer(0) << 8;                                                  \
        (word) |= p33_transfer(0);                                                                 \
    } while (0)

#define P33_WRITE_WORD(word)                                                                       \
    do {                                                                                           \
        uint32_t value = (word);                                                                   \
        p33_transfer(value >> 24);                                                                 \
        p33_transfer(value >> 16);                                                                 \
        p33_transfer(value >> 8);                                                                  \
        p33_transfer(value);                                                                       \
    } while (0)

#endif
