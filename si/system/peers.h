#ifndef SI_PEERS_H
#define SI_PEERS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { LE_PEERS = 10 };
enum { PEER_BLUETOOTH, PEER_SWITCH, PEER_PRIMARY, PEER_ALTERNATE, PROFILE_COUNT };

typedef struct {
    uint8_t link_key[16], address[6];
} ClassicPeer;

typedef struct {
    uint8_t address[6], peer_key[16], local_key[16];
} LePeer;

typedef struct {
    uint8_t signature, mode, option, alternate;
} SavedProfile;

_Static_assert(sizeof(SavedProfile) == 4 && offsetof(SavedProfile, option) == 2,
               "profile selection");
_Static_assert(sizeof(ClassicPeer[PROFILE_COUNT]) == 88, "Classic slot table");

typedef struct {
    uint8_t signature, last;
    LePeer peers[LE_PEERS];
} PeerHistory;

_Static_assert(sizeof(PeerHistory) == 382 && offsetof(PeerHistory, peers) == 2, "LE peer history");

typedef struct {
    uint8_t signature, flags, pair, connect;
    uint8_t local_key[16], identity_key[16], peer_key[16];
} FlashplayProfile;

/* FlashplayProfile.connect: an application waits for a phone that pairs or for
 * one that has paired before. */
enum { LE_CONNECT_PAIR = 1, LE_CONNECT_KNOWN = 3 };

_Static_assert(sizeof(ClassicPeer) == 22 && offsetof(ClassicPeer, address) == 16,
               "Classic pairing slot");
_Static_assert(sizeof(LePeer) == 38 && offsetof(LePeer, local_key) == 22, "LE pairing slot");
_Static_assert(sizeof(FlashplayProfile) == 52 && offsetof(FlashplayProfile, local_key) == 4 &&
                   offsetof(FlashplayProfile, peer_key) == 36,
               "Flashplay pairing");

/* The pairings. address and link_key belong to the peer of the current mode,
 * the slots below keep one peer for each mode. A change is stored by
 * profiles_save, once dirty is set. */
typedef struct {
    uint8_t address[6];
    uint8_t link_key[16];
    uint8_t local_address[6];
    ClassicPeer classic[PROFILE_COUNT];
    LePeer le[LE_PEERS];
    FlashplayProfile flashplay;
    uint8_t dirty;
    uint8_t delay;
    uint8_t alternate;
    uint8_t option;
} PeerState;

const PeerState *peers_state(void);
void peers_set_dirty(uint8_t value);
void peers_set_option(uint8_t value);
void peers_set_alternate(uint8_t value);

void profiles_load_peers(void);
void profiles_save(void);

/* Make a slot the peer that the next page or pairing uses. */
void peers_select(const ClassicPeer *peer);
/* The address of the active peer in the order of a page request. */
void read_page_address(uint8_t peer[6]);

/* The pairings kept in flash: the last peer and one per transport. */
void peers_load(SavedProfile *profile);
void flashplay_load(void);
/* The Flashplay pairing is edited in place while the phone pairs. */
FlashplayProfile *flashplay_profile(void);
LePeer *peers_le(void);

void peers_set_address(const uint8_t address[6]);
void peers_set_link_key(const uint8_t key[16]);
/* The console and the radio send an address from its last octet. */
void peers_set_reversed_address(const uint8_t reversed[6]);
void peers_set_local_address(const uint8_t address[6]);
/* Each mode has an own address, which differs in this octet. */
void peers_set_local_profile(uint8_t octet);

/* Count one tick down. True on the tick that ends the wait. */
bool peers_count_delay(void);

#endif
