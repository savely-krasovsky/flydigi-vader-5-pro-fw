#ifndef SI_LE_ADV_H
#define SI_LE_ADV_H

#include "bluetooth/le_link.h"
#include "bluetooth/le_slot.h"

/* HCI uses little-endian intervals. The 15-byte command is followed
 * immediately by the advertising data length, with no tail padding. */
typedef struct {
    uint16_t minimum, maximum;
    uint8_t mode, address_kind;
    LeAddress peer;
    uint8_t channels, filter;
} __attribute__((packed)) AdvParameters;

typedef struct {
    uint8_t length, bytes[31];
} AdvData;

typedef struct {
    LeSlot *slot;
    LeAddress local, peer;
    unsigned timer;
} Advertiser;

enum {
    LE_ADV_CONNECTABLE,
    LE_ADV_DIRECTED_HIGH,
    LE_ADV_SCANNABLE,
    LE_ADV_NONCONNECTABLE,
    LE_ADV_DIRECTED_LOW
};

typedef struct {
    uint8_t active;
    Advertiser *sender;
    AdvParameters parameters;
    AdvData data, response;
    uint8_t reserved[29];
} Advertising;

_Static_assert(sizeof(Advertiser) == 24 && offsetof(Advertiser, timer) == 20,
               "LE advertising context");
_Static_assert(sizeof(AdvParameters) == 15 && offsetof(AdvParameters, channels) == 13,
               "HCI advertising parameters");
_Static_assert(sizeof(AdvData) == 32 && offsetof(AdvData, bytes) == 1, "LE advertising data");
_Static_assert(sizeof(Advertising) == 116 && offsetof(Advertising, sender) == 4 &&
                   offsetof(Advertising, parameters) == 8 && offsetof(Advertising, data) == 23 &&
                   offsetof(Advertising, response) == 55,
               "LE advertising state");

enum { LE_PUBLIC, LE_RANDOM, LE_PUBLIC_IDENTITY, LE_RANDOM_IDENTITY };

extern Advertising *advertising;
void le_directed_peer(Advertiser *sender);
void le_local_address(LeAddress *local, unsigned kind);
void le_adv_local(LeSlot *slot, LeAddress *local, unsigned kind);
uint8_t le_adv_schedule(Advertiser *sender);
void le_directed_timeout(void *context);

extern uint8_t le_request_rejected;
void le_filter_request(const struct LeReceive *packet);
int le_adv_parameters(const uint8_t *parameters);
void le_adv_data(const uint8_t *parameters);
void le_scan_response(const uint8_t *parameters);
uint8_t le_adv_enable(void);
int le_adv_disable(void);

static inline LeSlot *le_advertising_slot(void)
{
    return advertising && advertising->sender ? advertising->sender->slot : NULL;
}

/* Enabling advertising and retrying a rejected connection both acquire
 * a fresh slot before scheduling the first event. */
extern const LeCallbacks advertiser_callbacks;
static inline uint8_t le_start_advertiser(Advertiser *sender)
{
    sender->slot = le_slot_open();
    le_set_callbacks(sender->slot->radio, sender, &advertiser_callbacks);
    uint8_t status = le_adv_schedule(sender);
    if (!status)
        advertising->active = 1;
    return status;
}

#endif
