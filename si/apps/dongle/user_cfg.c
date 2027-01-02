#include "user_cfg.h"
#include "app_config.h"
#include "records.h"
#include "base/state.h"
#include "btctrler/bytes.h"
#include "btctrler/radio_setup.h"
#include "driver/boot.h"
#include "driver/random.h"
#include <stddef.h>
#include <string.h>

/* A kit update must not redirect reads or writes on an existing board. */
_Static_assert(CFG_USER_DEFINE_BEGIN == 1 && CFG_USER_DEFINE_END == 49 &&
                   CFG_STORE_VM_ONLY_BEGIN == 50 && CFG_STORE_VM_ONLY_END == 99 &&
                   CFG_STORE_VM_BIN_BTIF_BEGIN == 100 && CFG_STORE_VM_BIN_BTIF_END == 127 &&
                   CFG_STORE_BIN_ONLY_BEGIN == 512 && CFG_STORE_BIN_ONLY_END == 700,
               "SI configuration storage ranges");
_Static_assert(CFG_BT_NAME == 101 && CFG_BT_MAC_ADDR == 102 && CFG_BT_FRE_OFFSET == 110 &&
                   CFG_BT_RF_POWER_ID == 601 && CFG_TWS_PAIR_CODE_ID == 602 && CFG_AEC_ID == 604 &&
                   CFG_LRC_ID == 607,
               "SI configuration IDs");

const int vm_max_size_config = VM_MAX_SIZE_CONFIG;
const struct btif_item btif_table[] = {{CFG_BT_MAC_ADDR, 6}, {CFG_BT_FRE_OFFSET, 6}, {0, 0}};

typedef struct {
    char name[32];
    uint8_t address[6];
    uint8_t rf_power, dac_gain, mic_gain;
    uint8_t pair_code[2], local_address[6];
} BluetoothSettings;

_Static_assert(sizeof(BluetoothSettings) == 49 && offsetof(BluetoothSettings, address) == 32 &&
                   offsetof(BluetoothSettings, pair_code) == 41,
               "BR23 Bluetooth configuration");

typedef struct {
    int8_t music_volume, call_volume, tone_volume;
    uint8_t volume_sync, dac_gain, mic_gain, rf_power;
    uint8_t before_timeouts[17];
    uint16_t auto_off_seconds, warning_voltage, cutoff_voltage;
    uint8_t usb_mic_gain;
} UserSettings;

_Static_assert(sizeof(UserSettings) == 32 && offsetof(UserSettings, rf_power) == 6 &&
                   offsetof(UserSettings, auto_off_seconds) == 24 &&
                   offsetof(UserSettings, usb_mic_gain) == 30,
               "BR23 application settings");

/* Only the gain of the DAC is read again. The rest is for sound, which this board
 * does not have. The comparison with the factory image covers all of it. */
MODULE_STATE struct {
    uint8_t test_address[6];
    UserSettings settings;
} user_config;

static BluetoothSettings bluetooth_settings = {
    .name = "JL-BR22",
    .address = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
    .rf_power = 10,
    .dac_gain = 25,
    .mic_gain = 7,
    .pair_code = {0x88, 0x66},
    .local_address = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
};

typedef struct {
    uint8_t mic_gain, dac_gain;
    uint8_t parameters[34];
} EchoCancellation;

_Static_assert(sizeof(EchoCancellation) == 36 && offsetof(EchoCancellation, dac_gain) == 1,
               "AEC record");

static void load_name(char *scratch)
{
    size_t capacity = sizeof bluetooth_settings.name;
    int size = syscfg_read(CFG_BT_NAME, scratch, capacity);
    if (size < 0)
        return;
    memset(bluetooth_settings.name, 0, capacity);
    if (size >= (int)capacity) {
        memcpy(bluetooth_settings.name, scratch, capacity);
        bluetooth_settings.name[capacity - 1] = 0;
    } else {
        memcpy(bluetooth_settings.name, scratch, size);
    }
}

static void load_power(void)
{
    enum { RF_POWER = 10 };
    /* Volatile keeps both writes, which the comparison with the factory image
     * tells apart. */
    volatile uint8_t *rf_power = &user_config.settings.rf_power;
    if (syscfg_read(CFG_BT_RF_POWER_ID, &user_config.settings.rf_power, sizeof *rf_power) < 0)
        *rf_power = RF_POWER;
    /* This board has the same power whatever the record says. */
    *rf_power = RF_POWER;
    radio_set_max_power();
}

/* aec comes from the caller, because a short record leaves the rest as it was. */
static void load_gains(EchoCancellation *aec)
{
    enum { DEFAULT_MIC_GAIN = 6, DEFAULT_DAC_GAIN = 22, DEFAULT_USB_MIC_GAIN = 7 };
    UserSettings *settings = &user_config.settings;
    if (syscfg_read(CFG_AEC_ID, aec, sizeof *aec) > 0) {
        settings->mic_gain = aec->mic_gain;
        settings->dac_gain = aec->dac_gain;
    } else {
        settings->mic_gain = DEFAULT_MIC_GAIN;
        settings->dac_gain = DEFAULT_DAC_GAIN;
    }
    uint8_t gain = 0xff;
    if (syscfg_read(RECORD_USB_MIC_GAIN, &gain, sizeof gain) < 0)
        gain = DEFAULT_USB_MIC_GAIN;
    settings->usb_mic_gain = gain;
}

static void set_board_values(void)
{
    enum { VOLUME = 30, VOLUME_SYNC = 127, AUTO_OFF_SECONDS = 180 };
    /* In units of 10 mV. */
    enum { CUTOFF_VOLTAGE = 330, WARNING_VOLTAGE = 340 };
    UserSettings *settings = &user_config.settings;
    settings->music_volume = VOLUME;
    settings->tone_volume = VOLUME;
    settings->call_volume = (int8_t)settings->dac_gain;
    settings->volume_sync = VOLUME_SYNC;
    settings->cutoff_voltage = CUTOFF_VOLTAGE;
    settings->warning_voltage = WARNING_VOLTAGE;
    settings->auto_off_seconds = AUTO_OFF_SECONDS;
}

static const uint8_t erased_address[BT_ADDRESS_BYTES] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

static void replace_address(uint8_t address[BT_ADDRESS_BYTES])
{
    random_fill_words(address, BT_ADDRESS_BYTES);
    syscfg_write(CFG_BT_MAC_ADDR, address, BT_ADDRESS_BYTES);
}

static void load_address(void)
{
    uint8_t address[BT_ADDRESS_BYTES];
    const uint8_t zero[BT_ADDRESS_BYTES] = {0};
    if (syscfg_read(CFG_BT_MAC_ADDR, address, sizeof address) != sizeof address ||
        !memcmp(address, erased_address, sizeof address) || !memcmp(address, zero, sizeof address))
        replace_address(address);

    /* Read again, so the two are the same unless the record cannot be written. */
    uint8_t *test = user_config.test_address;
    syscfg_read(CFG_BT_MAC_ADDR, test, BT_ADDRESS_BYTES);
    if (!memcmp(test, erased_address, BT_ADDRESS_BYTES))
        replace_address(test);
    memcpy(bluetooth_settings.address, address, sizeof address);
}

void user_config_load(void)
{
    enum { NAME_WORKSPACE = 128, DEFAULT_PAIR_CODE = 0x88 };
    /* The record of a SniffWindow is without its last byte, which is padding. */
    enum { SNIFF_RECORD_BYTES = 9 };
    EchoCancellation aec;
    SniffWindow window;
    char scratch[NAME_WORKSPACE] = {0};
    load_name(scratch);
    uint8_t *code = bluetooth_settings.pair_code;
    if (syscfg_read(CFG_TWS_PAIR_CODE_ID, code, sizeof bluetooth_settings.pair_code) < 0)
        code[0] = code[1] = DEFAULT_PAIR_CODE;
    load_power();
    load_gains(&aec);
    set_board_values();
    load_address();
    if (syscfg_read(CFG_LRC_ID, &window, SNIFF_RECORD_BYTES) > 0)
        radio_sniff_configure(&window);
    radio_sniff_init();
}

const uint8_t *bluetooth_address(void)
{
    return bluetooth_settings.address;
}
