#ifndef SI_USER_CONFIG_H
#define SI_USER_CONFIG_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char name[32];
    uint8_t address[6];
    uint8_t rf_power, dac_gain, mic_gain;
    uint8_t pair_code[2], local_address[6];
} BluetoothSettings;

_Static_assert(sizeof(BluetoothSettings) == 49 && offsetof(BluetoothSettings, address) == 32 &&
                   offsetof(BluetoothSettings, pair_code) == 41,
               "BR23 Bluetooth configuration");

/* Fields shared with the board's power and audio services. */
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

/* The address of this controller, six bytes. */
const uint8_t *bluetooth_address(void);
void user_config_load(void);

#endif
