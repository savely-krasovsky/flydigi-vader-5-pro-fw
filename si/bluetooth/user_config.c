#include "bluetooth/user_config.h"
#include "base/state.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/sniff_window.h"
#include "driver/random.h"
#include "storage/router.h"
#include <string.h>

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

/* Only the two gain fields of the echo cancellation record are consumed. */
typedef struct {
    uint8_t mic_gain, dac_gain;
    uint8_t parameters[34];
} EchoCancellation;

_Static_assert(sizeof(EchoCancellation) == 36 && offsetof(EchoCancellation, dac_gain) == 1,
               "AEC record");

static void load_name(char *scratch)
{
    size_t capacity = sizeof bluetooth_settings.name;
    int size = records_read(RECORD_BT_NAME, scratch, capacity);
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

void user_config_load(void)
{
    /* The SDK clears the entire parser workspace twice, then requests
     * only the 32-byte name. Short AEC and LRC reads leave their tails
     * untouched in separate locals. */
    char scratch[128] = {0};
    memset(scratch, 0, sizeof scratch);
    load_name(scratch);
    uint8_t *code = bluetooth_settings.pair_code;
    if (records_read(RECORD_TWS_CODE, code, 2) < 0)
        code[0] = code[1] = 0x88;

    UserSettings *settings = &user_config.settings;
    /* A failed read publishes the default before the unconditional
     * board override. Both writes are visible to the radio service. */
    enum { DEFAULT_RF_POWER = 10, BOARD_RF_POWER = 10 };
    volatile uint8_t *rf_power = &settings->rf_power;
    if (records_read(RECORD_RF_POWER, &settings->rf_power, 1) < 0)
        *rf_power = DEFAULT_RF_POWER;
    *rf_power = BOARD_RF_POWER;
    radio_set_max_power();

    EchoCancellation aec;
    if (records_read(RECORD_AEC, &aec, sizeof aec) > 0) {
        settings->mic_gain = aec.mic_gain;
        settings->dac_gain = aec.dac_gain;
    } else {
        settings->mic_gain = 6;
        settings->dac_gain = 22;
    }
    uint8_t gain = 0xff;
    if (records_read(RECORD_USB_MIC_GAIN, &gain, 1) < 0)
        gain = 7;
    settings->usb_mic_gain = gain;
    settings->music_volume = 30;
    settings->tone_volume = 30;
    settings->call_volume = settings->dac_gain;
    settings->volume_sync = 127;
    settings->cutoff_voltage = 330;
    settings->warning_voltage = 340;
    settings->auto_off_seconds = 180;

    const uint8_t erased[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    uint8_t address[6], zero[6] = {0};
    if (records_read(RECORD_ADDRESS, address, sizeof address) != sizeof address ||
        !memcmp(address, erased, sizeof address) || !memcmp(address, zero, sizeof address)) {
        random_fill_words(address, sizeof address);
        records_write(RECORD_ADDRESS, address, sizeof address);
    }

    /* The test fixture gets a separate readback. Its erased-value fallback
     * does not replace the address selected for the local controller. */
    uint8_t *test = user_config.test_address;
    records_read(RECORD_ADDRESS, test, sizeof address);
    if (!memcmp(test, erased, sizeof address)) {
        random_fill_words(test, sizeof address);
        records_write(RECORD_ADDRESS, test, sizeof address);
    }
    memcpy(bluetooth_settings.address, address, sizeof address);

    /* The nine-byte LRC record excludes the tail padding of SniffWindow. */
    SniffWindow window;
    if (records_read(RECORD_LRC, &window, 9) > 0)
        radio_sniff_configure(&window);
    radio_sniff_init();
}

const uint8_t *bluetooth_address(void)
{
    return bluetooth_settings.address;
}
