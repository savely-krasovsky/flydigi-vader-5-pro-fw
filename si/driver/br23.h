#ifndef SI_BR23_H
#define SI_BR23_H

#include <stddef.h>
#include <stdint.h>

/* The loader maps internal RAM at zero. The RTC handler samples its
 * first byte once, before reading the P33 pending bits. */
#define RTC_WAKE_SELECTOR (*(volatile const uint8_t *)(uintptr_t)0)

/* BR23 low-speed bus. Even narrow peripheral accesses use a word. */
typedef struct {
    volatile uint32_t output;
    volatile const uint32_t input;
    volatile uint32_t direction, digital, pullup, pulldown, high_drive, drive, digital_high;
} Gpio;

typedef struct {
    volatile uint32_t enable, edge, clear;
    volatile const uint32_t pending;
} Wakeup;

_Static_assert(sizeof(Wakeup) == 16 && offsetof(Wakeup, pending) == 12, "BR23 wakeup");
_Static_assert(offsetof(Gpio, pullup) == 16 && offsetof(Gpio, pulldown) == 20, "BR23 pulls");
_Static_assert(offsetof(Gpio, input) == 4 && offsetof(Gpio, direction) == 8, "BR23 GPIO");

typedef struct {
    volatile uint32_t control, begin, end;
} Mmu;

_Static_assert(sizeof(Mmu) == 12 && offsetof(Mmu, end) == 8, "BR23 MMU");

typedef struct {
    volatile uint32_t control, count, period;
} TickTimer;

_Static_assert(sizeof(TickTimer) == 12 && offsetof(TickTimer, period) == 8, "tick timer");

enum { CRYSTAL_HZ = 24000000 };

/* The control word of timers 0 to 3. They count the low-speed bus clock
 * unless another source is selected. */
enum {
    TIMER_COUNT = 1u << 0,
    TIMER_FROM_CRYSTAL = 2u << 2,
    TIMER_PRESCALE_SHIFT = 4,
    TIMER_CLEAR = 1u << 14,
    TIMER_ELAPSED = 1u << 15
};

#define TIMER0       ((TickTimer *)0x1e0400)
#define TIMER1       ((TickTimer *)0x1e0500)
#define TIMER3       ((TickTimer *)0x1e0700)
#define TICK_TIMER   ((TickTimer *)0x10f0ec)
#define SWI_CLEAR    (*(volatile uint32_t *)0x10f1a4)
#define MMU          ((Mmu *)0x100300)
#define GPIO_A       ((Gpio *)0x1e5000)
#define GPIO_B       ((Gpio *)0x1e5040)
#define GPIO_C       ((Gpio *)0x1e5080)
#define GPIO_D       ((Gpio *)0x1e50c0)
#define SD0_CONTROL  ((volatile uint32_t *)0x1e1400)
#define SD1_CONTROL  ((volatile uint32_t *)0x1e1500)
#define IIC_CONTROL0 (*(volatile uint32_t *)0x1e2400)
#define IIC_CONTROL1 (*(volatile uint32_t *)0x1e240c)

typedef struct {
    volatile uint32_t tx, rx;
} UsbDma;

#define USB_COUNTS          ((volatile uint32_t *)0x1e1808)
#define USB_CONTROL_ADDRESS (*(volatile uint32_t *)0x1e181c)
#define USB_DMA             ((UsbDma *)0x1e1820)
#define USB_CONTROL         (*(volatile uint32_t *)0x1e1800)
#define USB_IO              (*(volatile uint32_t *)0x1e5100)
#define WAKEUP              ((Wakeup *)0x1e5108)
#define IO_MAP0             (*(volatile uint32_t *)0x1e5118)
#define IO_MAP1             (*(volatile uint32_t *)0x1e511c)
#define INPUT_MAP           (*(volatile uint32_t *)0x1e5120)
#define POWER_CONTROL       (*(volatile uint32_t *)0x1e0000)

#define USB_CONTROL1    (*(volatile uint32_t *)0x1e1804)
#define USB_IO1         (*(volatile uint32_t *)0x1e5104)
#define WIRELESS_ANALOG ((volatile uint32_t *)0x1e1900)
#define DAC_CONTROL7    (*(volatile uint32_t *)0x1e19dc)
#define AUDIO_ADC       ((volatile uint32_t *)0x1e19e0)
#define ADC_CONTROL     (*(volatile uint32_t *)0x1e3100)
#define ADC_RESULT      (*(volatile const uint32_t *)0x1e3104)
#define ADC_AUDIO_MUX   (*(volatile uint32_t *)0x1e19ec)
#define ADC_FM_MUX      (*(volatile uint32_t *)0x1e1964)
#define CRC             ((Crc *)0x1e3500)
#define RC_COUNT        (*(volatile const uint32_t *)0x1e3604)
#define RC_CONTROL      (*(volatile uint32_t *)0x1e3600)
#define TOUCH_CONTROL   ((volatile uint32_t *)0x1e3c00)
#define LCD_CONTROL     (*(volatile uint32_t *)0x1e5300)

typedef struct {
    volatile uint32_t input, result;
} Crc;

_Static_assert(offsetof(Crc, result) == 4, "hardware CRC");

typedef struct {
    volatile uint32_t control, data;
} P33Bus;

_Static_assert(sizeof(P33Bus) == 8 && offsetof(P33Bus, data) == 4, "P33 SPI");

typedef struct {
    volatile uint32_t control, divider, command, base, queued;
} SerialFlash;

_Static_assert(offsetof(SerialFlash, divider) == 4, "serial flash controller");

typedef struct {
    volatile uint32_t control, reserved, end, start;
} FlashWindow;

_Static_assert(offsetof(FlashWindow, start) == 12, "flash window");

typedef struct {
    volatile uint32_t command, write_data;
    volatile const uint32_t read_data;
    volatile uint32_t enable, clear;
    volatile const uint32_t pending;
    volatile uint32_t event_trigger;
    volatile uint32_t status, sleep_remainder, sleep_slots, sleep_slots_high;
    volatile const uint32_t bit_count;
    volatile uint32_t event_enable;
    volatile const uint32_t event_pending;
} LeRegisters;

_Static_assert(offsetof(LeRegisters, enable) == 12 && offsetof(LeRegisters, status) == 28 &&
                   offsetof(LeRegisters, sleep_remainder) == 32 &&
                   offsetof(LeRegisters, sleep_slots_high) == 40 &&
                   offsetof(LeRegisters, bit_count) == 44 &&
                   offsetof(LeRegisters, event_enable) == 48,
               "LE anchor and event port");

typedef struct {
    volatile uint32_t control, input, key, block[4], nonce, header;
    volatile uint32_t source, destination, length, mic_length;
    volatile const uint32_t tag[4];
} AesRegisters;

_Static_assert(offsetof(AesRegisters, nonce) == 28 && offsetof(AesRegisters, tag) == 52,
               "BR23 AES DMA");
#define RANDOM_NUMBER  (*(volatile const uint32_t *)0x1e3b00)
#define AES            ((AesRegisters *)0x1e4300)
#define LE_CONTROL     (*(volatile uint32_t *)0x1c8000)
#define LE_TX_PHASE    (*(volatile uint32_t *)0x1c8008)
#define LE_SLOT_PHASE  (*(volatile uint32_t *)0x1c800c)
#define LE_TURNAROUND  (*(volatile uint32_t *)0x1c8010)
#define LE_RX_DELAY    (*(volatile uint32_t *)0x1c8014)
#define LE_GUARD       (*(volatile uint32_t *)0x1c8018)
#define BT_LE_ENABLE   (*(volatile uint32_t *)0x1cfc80)
#define BT_LE_BASE     (*(volatile uint32_t *)0x1cfc84)
#define BT_LE_END      (*(volatile uint32_t *)0x1cfcbc)
#define LE_PORT        ((LeRegisters *)0x1c801c)
#define FLASH_WINDOW   ((FlashWindow *)0x1f0300)
#define CACHE_CONTROL  (*(volatile uint32_t *)0x101000)
#define SFC            ((SerialFlash *)0x1f0200)
#define SYSTEM_DIVIDER (*(volatile uint32_t *)0x1e0008)
#define CLOCK_CONTROL0 (*(volatile uint32_t *)0x1e000c)
#define CLOCK_CONTROL2 (*(volatile uint32_t *)0x1e0014)
#define PLL_CONTROL    (*(volatile uint32_t *)0x1e0040)
#define PLL_CONTROL1   (*(volatile uint32_t *)0x1e0044)
#define DEBUG_CONTROL  (*(volatile const uint32_t *)0x100100)
#define PSRAM_CONTROL  (*(volatile const uint32_t *)0x1f0500)
#define RESET_SOURCE   (*(volatile const uint32_t *)0x1e00c0)
#define CHIP_ID        (*(volatile const uint32_t *)0x1e0200)
#define PLED_CONTROL   (*(volatile uint32_t *)0x1e5200)

typedef struct {
    volatile uint32_t control;
    union {
        volatile uint32_t clock;
        volatile const uint16_t low;
    } deadline[8];
} SlotTimerPort;

typedef struct {
    volatile uint32_t control, timing;
    volatile uint32_t tx_dc, modulation, tx_iq, rx_iq;
    volatile uint32_t rx_control, tx_control, divider, filter, gain;
} BtModem;

_Static_assert(offsetof(BtModem, tx_dc) == 8 && offsetof(BtModem, rx_iq) == 20 &&
                   offsetof(BtModem, divider) == 32,
               "BR23 modem");

typedef struct {
    volatile uint32_t control, threshold, attack, release, limit, offset;
    volatile uint32_t address, data;
} GainControl;

_Static_assert(offsetof(GainControl, data) == 28, "AGC programming port");

typedef struct {
    volatile const uint32_t status, i, q;
} IqMeasurement;

typedef struct {
    volatile uint32_t control, clock, source;
    IqMeasurement tx, rx;
} CalibrationPort;

_Static_assert(offsetof(CalibrationPort, tx) == 12 && offsetof(CalibrationPort, rx) == 24,
               "I/Q measurement port");

#define BT_CALIBRATION   ((CalibrationPort *)0x1cfdc0)
#define BT_CAPTURE       (*(volatile uint32_t *)0x1cfcb4)
#define BT_CAPTURE_BASE  (*(volatile uint32_t *)0x1cfcb8)
#define BT_AGC           ((GainControl *)0x1cfd80)
#define CLOCK_CONTROL1   (*(volatile uint32_t *)0x1e0010)
#define BT_CLOCK_CONTROL (*(volatile uint32_t *)0x1f1800)
#define BT_CLOCK_ENABLE  (*(volatile uint32_t *)0x1cfc78)
#define BT_RADIO_CONTROL (*(volatile uint32_t *)0x1cfc50)
#define BT_MODEM_ENABLE  (*(volatile uint32_t *)0x1cfc7c)
#define BT_MODEM         ((BtModem *)0x1cfc00)
#define BT_PLL_BASE      (*(volatile uint32_t *)0x1cfc88)
#define BT_MODEM_DELAY   (*(volatile uint32_t *)0x1cfc98)
#define BT_MODEM_PHASE   (*(volatile uint32_t *)0x1cfc9c)
#define BT_MODEM_OFFSET  (*(volatile uint32_t *)0x1cfca0)

/* Two synchronous voice channels share the BR/EDR clock. */
typedef struct {
    volatile uint32_t control, timing, length, tx, rx, interval, format;
    uint32_t reserved[5];
} VoicePort;

_Static_assert(sizeof(VoicePort) == 48 && offsetof(VoicePort, tx) == 12 &&
                   offsetof(VoicePort, format) == 24,
               "Synchronous channel registers");

#define BT_VOICE         ((VoicePort *)0x1c0120)
#define BT_RX_WINDOW     (*(volatile uint32_t *)0x1c0028)
#define BT_SLOT_TIMING   (*(volatile uint32_t *)0x1c002c)
#define BT_WINDOW        (*(volatile uint32_t *)0x1c0058)
#define BT_WINDOW_OFFSET (*(volatile uint32_t *)0x1c005c)
#define BT_RADIO_GUARD   (*(volatile uint32_t *)0x1c007c)
#define BT_RADIO_TIMING  (*(volatile uint32_t *)0x1c0080)
#define BT_RADIO_DELAY   (*(volatile uint32_t *)0x1c0084)

/* Adaptive frequency hopping maps for the three BR/EDR frames. */
typedef struct {
    volatile uint32_t low, middle, high;
} AfhBank;
_Static_assert(sizeof(AfhBank) == 12, "AFH register bank");
#define BT_AFH              ((AfhBank *)0x1c0090)
#define BT_INQUIRY_RESPONSE (*(volatile uint32_t *)0x1c00c0)
#define BT_INQUIRY_BUFFER   (*(volatile uint32_t *)0x1c00c4)
#define BT_TEST_PATTERN     (*(volatile uint32_t *)0x1c00d0)
#define BT_DISCOVERY_CLOCK  (*(volatile uint32_t *)0x1c00e4)
#define BT_TEST_CONTROL     (*(volatile uint32_t *)0x1c00f0)
#define BT_TEST_DATA        (*(volatile uint32_t *)0x1c00f4)
#define BT_COMMON_TIMING    (*(volatile uint32_t *)0x1cfc48)
#define BT_CONTROL_BASE     0x1c0000u
#define BT_CONTROL          (*(volatile uint32_t *)BT_CONTROL_BASE)
#define BT_INTERRUPT_MASK   (*(volatile uint32_t *)0x1c000c)
#define BT_INTERRUPT_STATUS (*(volatile const uint32_t *)0x1c0010)
#define BT_INTERRUPT_CLEAR  (*(volatile uint32_t *)0x1c0018)
#define BT_SLEEP_CONTROL    (*(volatile uint32_t *)0x1c0030)
#define BT_PHASE_ADJUST     (*(volatile uint32_t *)0x1c0040)
#define BT_CLOCK_ADJUST     (*(volatile uint32_t *)0x1c0044)
#define BT_COMMON_CONTROL   (*(volatile uint32_t *)0x1cfc40)
#define BT_SLOT_TIMERS      ((SlotTimerPort *)0x1cfd40)
#define BT_CLOCK_LATCH      (*(volatile uint32_t *)0x1c001c)
#define BT_NATIVE_CLOCK     (*(volatile const uint32_t *)0x1c0020)
#define BT_BIT_CLOCK        (*(volatile const uint32_t *)0x1c0024)
#define BT_PHASE            (*(volatile const uint32_t *)0x1cfc6c)
#define BT_WAKE_CONTROL     (*(volatile uint32_t *)0x1cfc70)
#define BT_FREQUENCY_ERROR  (*(volatile const uint32_t *)0x1cfc18)
#define BT_EXCHANGE_BASE    (*(volatile uint32_t *)0x1cfc44)
#define PMU_CONTROL         (*(volatile uint32_t *)0x1e3e00)
#define RTC_CONTROL         (*(volatile uint32_t *)0x1e3e04)
#define P33                 ((P33Bus *)0x1e3e08)

/* POWER_CONTROL */
enum { POWER_DOWN_CORE = 1u << 2, RESET_CPU = 1u << 4 };

/* CLOCK_CONTROL0. With the oscillator bit of the main source clear the core
 * runs from the RC oscillator. */
enum {
    CLOCK_RC_ENABLE = 1u << 0,
    CLOCK_RC_FAST = 1u << 1,
    CLOCK_TEST_SOURCE = 3u << 2,
    CLOCK_CRYSTAL_SOURCE = 3u << 4,
    CLOCK_MAIN_OSCILLATOR = 1u << 8
};

/* PMU_CONTROL */
enum {
    PMU_CLIENT_TIMER_IRQ = 1u << 2,
    PMU_SYSTEM_TIMER_IRQ = 1u << 3,
    PMU_POWER_DOWN = 1u << 4,
    PMU_HOLD_FLASH_PINS = 1u << 14
};

/* The mask ROM transfer also accepts identical source and destination.
 * Do not give that call the C library memcpy overlap contract. */
void *rom_copy(void *dst, const void *src, size_t size);
void nvram_set_boot_state(unsigned state);
void rom_sfc_suspend(unsigned mode);
void rom_sfc_resume(unsigned mode);

#endif
