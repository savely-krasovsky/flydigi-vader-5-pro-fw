#ifndef SI_HOST_EVENT_H
#define SI_HOST_EVENT_H

#include <stddef.h>
#include <stdint.h>

/* HCI events start at the code, after the host queue's length byte.
 * The controller writes little-endian fields at byte offsets. Keep
 * each handle as two octets even where the host only reads the first. */
typedef struct {
    uint8_t code, length;
} HciEventHeader;

/* Common prefix of Authentication Complete, Encryption Change,
 * Connection Complete, Disconnection Complete and Mode Change. */
typedef struct {
    HciEventHeader header;
    uint8_t status, handle[2];
} HciLinkStatus;

typedef struct {
    HciLinkStatus link;
    uint8_t address[6], type, encryption;
} HciConnectionComplete;

typedef struct {
    HciEventHeader header;
    uint8_t address[6], device_class[3], type;
} HciConnectionRequest;

typedef struct {
    HciLinkStatus link;
    uint8_t reason;
} HciDisconnection;

typedef struct {
    HciLinkStatus link;
    uint8_t mode, interval[2];
} HciModeChange;

/* Both controller workers post one handle and packet count at a time. */
typedef struct {
    HciEventHeader header;
    uint8_t handles, handle[2], count[2];
} HciCompletedPackets;

typedef struct {
    HciEventHeader header;
    uint8_t address[6], key[16], type;
} HciKeyNotification;

typedef struct {
    HciEventHeader header;
    uint8_t subevent;
} HciLeMeta;

/* Shared by LE Connection Complete and LE Connection Update Complete. */
typedef struct {
    HciLeMeta meta;
    uint8_t status, handle[2];
} HciLeStatus;

typedef struct {
    HciLeStatus link;
    uint8_t role, address_type, address[6];
    uint8_t interval[2], latency[2], timeout[2], accuracy;
} HciLeConnection;

_Static_assert(sizeof(HciEventHeader) == 2 && sizeof(HciLinkStatus) == 5 &&
                   offsetof(HciLinkStatus, handle) == 3,
               "HCI link status");
_Static_assert(sizeof(HciConnectionComplete) == 13 &&
                   offsetof(HciConnectionComplete, address) == 5 &&
                   sizeof(HciConnectionRequest) == 12 && offsetof(HciConnectionRequest, type) == 11,
               "HCI Classic connections");
_Static_assert(sizeof(HciDisconnection) == 6 && offsetof(HciDisconnection, reason) == 5 &&
                   sizeof(HciModeChange) == 8 && offsetof(HciModeChange, interval) == 6,
               "HCI link events");
_Static_assert(sizeof(HciCompletedPackets) == 7 && offsetof(HciCompletedPackets, count) == 5 &&
                   sizeof(HciKeyNotification) == 25 && offsetof(HciKeyNotification, key) == 8,
               "HCI completion and notification events");
_Static_assert(sizeof(HciLeMeta) == 3 && offsetof(HciLeStatus, handle) == 4 &&
                   sizeof(HciLeConnection) == 21 && offsetof(HciLeConnection, address) == 8,
               "HCI LE connection events");

#endif
