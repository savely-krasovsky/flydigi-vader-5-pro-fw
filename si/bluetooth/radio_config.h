#ifndef SI_RADIO_CONFIG_H
#define SI_RADIO_CONFIG_H

#include <stddef.h>
#include <stdint.h>

enum { RADIO_LEVELS = 10, RADIO_CHANNELS = 81, RADIO_BANK_LIMITS = 31 };

/* The analog tuning code increments by one per MHz, starting at
 * 79 for the first entry in the 2400..2480 MHz channel table. */
enum { RADIO_BAND_START_MHZ = 2400, RADIO_TUNE_BASE = 79 };

typedef struct {
    uint16_t classic : 4;
    uint16_t page : 4;
    uint16_t inquiry : 4;
    uint16_t le : 4;
} RadioPower;

/* The baseband walks these three words for each channel. */
enum { RADIO_PLL_CONTROL, RADIO_PLL_DIVIDER, RADIO_PLL_SETTLE, RADIO_PLL_WORDS };
_Static_assert(RADIO_PLL_WORDS * sizeof(uint32_t) == 12, "Channel PLL stride");

typedef struct {
    RadioPower maximum;
    uint8_t classic_power, le_power, ldo, bias;
    uint8_t divider_21, divider_40, divider_50;
    uint8_t high_power, production_test, cycles_per_us, pll_parameter, pll_enable, started;
    int16_t oscillator_offset;
    uint8_t calibrated, crystal, bank_drop, bank_rise, bandwidth_trim, tx_rx_status;
    uint8_t bank_limit[RADIO_BANK_LIMITS];
    uint8_t first_bank;
    uint32_t pll[RADIO_CHANNELS * RADIO_PLL_WORDS];
} RadioConfig;

/* The SI board places the delay scale and PLL limits one and two bytes
 * later, respectively, than the public BR23 analog library. */
_Static_assert(sizeof(RadioPower) == 2 && sizeof(RadioConfig) == 1028 &&
                   offsetof(RadioConfig, classic_power) == 2 &&
                   offsetof(RadioConfig, le_power) == 3 &&
                   offsetof(RadioConfig, cycles_per_us) == 11 &&
                   offsetof(RadioConfig, oscillator_offset) == 16 &&
                   offsetof(RadioConfig, calibrated) == 18 &&
                   offsetof(RadioConfig, tx_rx_status) == 23 &&
                   offsetof(RadioConfig, bank_limit) == 24 &&
                   offsetof(RadioConfig, first_bank) == 55 && offsetof(RadioConfig, pll) == 56,
               "Common radio configuration");

/* Record 110 has no padding between the CRC and the signed 32-bit correction. */
typedef struct {
    uint16_t crc;
    int32_t offset;
} __attribute__((packed)) OscillatorRecord;

_Static_assert(sizeof(OscillatorRecord) == 6 && offsetof(OscillatorRecord, offset) == 2,
               "Radio oscillator record");

extern RadioConfig radio_config;
void radio_set_clock(unsigned frequency);
void radio_set_fixed_power(void);
void radio_set_max_power(void);

/* Q20 frequency correction relative to the 24 MHz crystal. Shift
 * in unsigned arithmetic before the signed division. */
#define RADIO_PLL_CORRECTION(offset) ((int32_t)((0u - (uint16_t)(offset)) << 20) / 24000)

uint32_t radio_tx_power(unsigned level);
uint32_t radio_tx_settings(unsigned level);
uint8_t radio_pll_bank(uint8_t frequency);
uint8_t radio_calibrated(void);
void radio_adjust_offset(int delta);
void radio_save_offset(void);
unsigned radio_read_trim(void);
unsigned radio_next_slot(void);

#endif
