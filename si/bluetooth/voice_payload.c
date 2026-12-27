#include "bluetooth/voice.h"

/* Standard mSBC silence, with the two-byte H2 header supplied separately.
 * Each group of four blocks occupies 104 bits. */
#define SILENT_GROUP 0x77, 0x6d, 0xb6, 0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb, 0x6d, 0xdd, 0xb6, 0xdb
const uint8_t msbc_silence[] = {
    0xad, 0,    0,    0xc5, 0,    0,    0,    0,    SILENT_GROUP, SILENT_GROUP, SILENT_GROUP,
    0x77, 0x6d, 0xb6, 0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb,         0x6c,         0};
#undef SILENT_GROUP
const uint16_t h2_sequence[] = {0, 3, 12, 15};
_Static_assert(sizeof msbc_silence + 2 == 2 * VOICE_HALF, "Wideband voice payload");
