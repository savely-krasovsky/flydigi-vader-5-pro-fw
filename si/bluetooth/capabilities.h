#ifndef SI_BLUETOOTH_CAPABILITIES_H
#define SI_BLUETOOTH_CAPABILITIES_H

#include <stddef.h>
#include <stdint.h>

enum { HANDLE_MASK = 0xfff, LAST_FEATURE_PAGE = 2 };

typedef struct {
    /* The host parameter block and pending handles are byte addressed. */
    uint8_t acl_size[2], sco_size[2], acl_packets[2], sco_packets[2];
} HostBufferSize;

_Static_assert(sizeof(HostBufferSize) == 8 && offsetof(HostBufferSize, sco_size) == 2 &&
                   offsetof(HostBufferSize, acl_packets) == 4 &&
                   offsetof(HostBufferSize, sco_packets) == 6,
               "Host Buffer Size parameters");

typedef struct {
    uint8_t handle[2], reason;
} HciDisconnect;

typedef struct {
    uint8_t event_mask[8];
    uint8_t hci_version;
    uint16_t hci_revision;
    uint8_t lmp_version;
    uint16_t lmp_subversion, manufacturer;
    uint8_t commands[64];
    uint8_t pairing_hash[16], pairing_randomizer[16];
    uint8_t address_sum, address[6];
    uint8_t features[LAST_FEATURE_PAGE + 1][8];
    uint8_t secure_connections;
    uint8_t default_policy : 3;
    uint8_t scan_enable : 3;
    uint8_t encryption_required : 1;
    uint8_t emitter : 1;
    HostBufferSize host;
    uint8_t version_handle[2];
    HciDisconnect disconnect;
} HciInfo;

_Static_assert(sizeof(HciDisconnect) == 3 && offsetof(HciDisconnect, reason) == 2,
               "Pending HCI disconnect");
_Static_assert(sizeof(HciInfo) == 160 && offsetof(HciInfo, hci_revision) == 10 &&
                   offsetof(HciInfo, commands) == 18 && offsetof(HciInfo, address) == 115 &&
                   offsetof(HciInfo, features) == 121 && offsetof(HciInfo, host) == 147 &&
                   offsetof(HciInfo, version_handle) == 155 && offsetof(HciInfo, disconnect) == 157,
               "Local controller parameters");

extern HciInfo hci_info;
void hci_init_version(void);
void hci_set_address(const uint8_t address[6]);
int hci_read_buffers(uint16_t opcode);
int hci_read_status(uint16_t opcode, const uint8_t *parameters);

#endif
