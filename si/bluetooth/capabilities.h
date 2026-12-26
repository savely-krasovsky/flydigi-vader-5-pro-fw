#ifndef SI_BLUETOOTH_CAPABILITIES_H
#define SI_BLUETOOTH_CAPABILITIES_H

#include <stddef.h>
#include <stdint.h>

enum { HANDLE_MASK = 0xfff, LAST_FEATURE_PAGE = 2 };

typedef struct {
    uint16_t acl_size, sco_size, acl_packets, sco_packets;
} HostBufferSize;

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
    uint8_t version_handle[2], disconnect_handle[2], disconnect_reason;
} HciInfo;

_Static_assert(sizeof(HciInfo) == 162 && offsetof(HciInfo, hci_revision) == 10 &&
                   offsetof(HciInfo, commands) == 18 && offsetof(HciInfo, address) == 115 &&
                   offsetof(HciInfo, features) == 121 && offsetof(HciInfo, host) == 148 &&
                   offsetof(HciInfo, disconnect_handle) == 158,
               "Local controller parameters");

extern HciInfo hci_info;
void hci_init_version(void);
void hci_set_address(const uint8_t address[6]);
int hci_read_buffers(uint16_t opcode);
int hci_read_status(uint16_t opcode, const uint8_t *parameters);

#endif
