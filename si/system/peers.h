#ifndef SI_PROFILES_H
#define SI_PROFILES_H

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

_Static_assert(sizeof(ClassicPeer) == 22 && offsetof(ClassicPeer, address) == 16,
               "Classic pairing slot");
_Static_assert(sizeof(LePeer) == 38 && offsetof(LePeer, local_key) == 22, "LE pairing slot");
_Static_assert(sizeof(FlashplayProfile) == 52 && offsetof(FlashplayProfile, local_key) == 4 &&
                   offsetof(FlashplayProfile, peer_key) == 36,
               "Flashplay pairing");

void profiles_load_peers(void);
void profiles_save(void);

/* Make a slot the peer that the next page or pairing uses. */
void peers_select(const ClassicPeer *peer);
/* The address of the active peer in the order of a page request. */
void read_page_address(uint8_t peer[6]);

#endif
