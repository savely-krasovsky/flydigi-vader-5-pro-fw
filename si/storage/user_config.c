#include "storage/user_config.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/sniff_window.h"
#include "driver/random.h"
#include "reconstruction/ram.h"
#include "storage/router.h"
#include <string.h>

BluetoothSettings bluetooth_settings = {
    .name = "JL-BR22",
    .address = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
    .rf_power = 10,
    .dac_gain = 25,
    .mic_gain = 7,
    .pair_code = {0x88, 0x66},
    .local_address = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
};

static const uint8_t erased_address[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

static void load_address(void)
{
    uint8_t address[6], zero[6] = {0};
    if (records_read(RECORD_ADDRESS, address, sizeof address) != sizeof address ||
        !memcmp(address, erased_address, sizeof address) ||
        !memcmp(address, zero, sizeof address)) {
        random_fill_words(address, sizeof address);
        records_write(RECORD_ADDRESS, address, sizeof address);
    }

    /* The test fixture gets a separate readback. Its erased-value fallback
     * does not replace the address selected for the local controller. */
    uint8_t *test = controller.test_address;
    records_read(RECORD_ADDRESS, test, sizeof address);
    if (!memcmp(test, erased_address, sizeof address)) {
        random_fill_words(test, sizeof address);
        records_write(RECORD_ADDRESS, test, sizeof address);
    }
    memcpy(bluetooth_settings.address, address, sizeof address);
}

static void load_name(void)
{
    char name[sizeof bluetooth_settings.name];
    int size = records_read(RECORD_BT_NAME, name, sizeof name);
    if (size < 0)
        return;
    memset(bluetooth_settings.name, 0, sizeof name);
    unsigned count = (unsigned)size < sizeof name ? (unsigned)size : sizeof name - 1;
    memcpy(bluetooth_settings.name, name, count);
}

static void load_levels(void)
{
    UserSettings *settings = &controller.settings;
    /* The board reads the configured power but always selects level 10. */
    records_read(RECORD_RF_POWER, &settings->rf_power, 1);
    settings->rf_power = 10;
    radio_set_max_power();

    uint8_t aec[36] = {0};
    if (records_read(RECORD_AEC, aec, sizeof aec) > 0) {
        settings->mic_gain = aec[0];
        settings->dac_gain = aec[1];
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
}

void user_config_load(void)
{
    load_name();
    uint8_t *code = bluetooth_settings.pair_code;
    if (records_read(RECORD_TWS_CODE, code, 2) < 0)
        code[0] = code[1] = 0x88;
    load_levels();
    load_address();

    /* The nine-byte LRC record excludes the tail padding of SniffWindow. */
    SniffWindow window = {.policy = 0};
    if (records_read(RECORD_LRC, &window, 9) > 0)
        radio_sniff_configure(&window);
    radio_sniff_init();
}
