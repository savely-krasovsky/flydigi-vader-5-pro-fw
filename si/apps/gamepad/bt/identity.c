#include "include_lib/btstack/product.h"
#include "include_lib/btctrler/bytes.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/peers.h"
#include <string.h>

/* Octet 3 of the Classic address. The console and a PC each see the pad
 * as a device of its own. */
enum LocalProfile {
    PROFILE_ALTERNATE = 0xe0,
    PROFILE_PRIMARY = 0xe6,
    PROFILE_BLUETOOTH = 0xe7,
    PROFILE_SWITCH = 0xe9
};

/* Class of device: the peripherals, with the kind in the low bits. */
enum { CLASS_JOYSTICK = 0x0504, CLASS_GAMEPAD = 0x0508, CLASS_LIMITED_DISCOVERABLE = 0x2000 };

enum { COMPLETE_UUID16_LIST = 3, COMPLETE_NAME = 9, DEVICE_ID = 0x10 };
enum { EXTENDED_RESPONSE_SIZE = 256 };

typedef struct {
    uint8_t length, type;
    char name[EXTENDED_RESPONSE_SIZE - 2];
} NameResponse;

typedef struct {
    uint8_t service_length, service_type, hid[2], pnp[2];
    uint8_t name_length, name_type;
    char name[24];
    uint8_t id_length, id_type, source[2], vendor[2], product[2], version[2];
    uint8_t reserved[214];
} DeviceResponse;

_Static_assert(sizeof(NameResponse) == EXTENDED_RESPONSE_SIZE &&
                   sizeof(DeviceResponse) == EXTENDED_RESPONSE_SIZE,
               "extended inquiry data");

#define XBOX_NAME    "Xbox Wireless Controller"
#define SWITCH_NAME  "Pro Controller"
#define GENERIC_NAME "Gamepad"
#define BLANK_NAME   "       "

/* Each length includes the type octet. Only the Xbox name omits its
 * terminator from the extended inquiry response. */
static const DeviceResponse xbox_response = {.service_length = 1 + 2 * sizeof(uint16_t),
                                             .service_type = COMPLETE_UUID16_LIST,
                                             .hid = {0x24, 0x11},
                                             .pnp = {0, 0x12},
                                             .name_length = sizeof XBOX_NAME,
                                             .name_type = COMPLETE_NAME,
                                             .name = XBOX_NAME,
                                             .id_length = 9,
                                             .id_type = DEVICE_ID,
                                             .source = {2},
                                             .vendor = {0x5e, 4},
                                             .product = {0xe0, 2},
                                             .version = {3, 9}};
static const NameResponse gamepad_response = {1 + sizeof GENERIC_NAME, COMPLETE_NAME, GENERIC_NAME};
static const NameResponse blank_response = {1 + sizeof BLANK_NAME, COMPLETE_NAME, BLANK_NAME};
static const NameResponse switch_response = {1 + sizeof SWITCH_NAME, COMPLETE_NAME, SWITCH_NAME};

void le_derive_address(uint8_t address[BT_ADDRESS_BYTES], const uint8_t classic[BT_ADDRESS_BYTES])
{
    /* Copy first, then sample the last two octets again. Each wraps independently. */
    enum { LE_ADDRESS_OFFSET = 34 };
    memcpy(address, classic, BT_ADDRESS_BYTES);
    address[4] = classic[4] + LE_ADDRESS_OFFSET;
    address[5] = classic[5] + LE_ADDRESS_OFFSET;
}

static uint8_t classic_address_octet(void)
{
    if (mode_state()->mode == MODE_FIXED_CLOCK)
        return peers_state()->alternate ? PROFILE_ALTERNATE : PROFILE_PRIMARY;
    if (mode_state()->mode == MODE_BLUETOOTH)
        return PROFILE_BLUETOOTH;
    return PROFILE_SWITCH;
}

const uint8_t *classic_local_address(void)
{
    peers_set_local_profile(classic_address_octet());
    return peers_state()->local_address;
}

const char *classic_local_name(void)
{
    switch (mode_state()->mode) {
        case MODE_FIXED_CLOCK:
            return peers_state()->alternate ? BLANK_NAME : GENERIC_NAME;
        case MODE_BLUETOOTH:
            return XBOX_NAME;
        default: /* Modes without a Classic identity use the Switch name. */
            return SWITCH_NAME;
    }
}

unsigned classic_device_class(void)
{
    if (mode_state()->mode == MODE_BLUETOOTH)
        return CLASS_GAMEPAD;
    if (mode_state()->mode == MODE_FIXED_CLOCK)
        return CLASS_JOYSTICK | CLASS_LIMITED_DISCOVERABLE;
    return CLASS_GAMEPAD | CLASS_LIMITED_DISCOVERABLE;
}

const uint8_t *classic_inquiry_response(void)
{
    if (mode_state()->mode == MODE_BLUETOOTH)
        return (const uint8_t *)&xbox_response;
    if (mode_state()->mode == MODE_FIXED_CLOCK)
        return (const uint8_t *)(peers_state()->alternate ? &blank_response : &gamepad_response);
    return (const uint8_t *)&switch_response;
}
