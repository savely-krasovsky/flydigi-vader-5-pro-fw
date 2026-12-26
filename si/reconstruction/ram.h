#ifndef SI_RAM_H
#define SI_RAM_H

#include "base/wire.h"
#include "input/motion.h"
#include "lighting/animation.h"
#include "link/bus.h"
#include "link/frame.h"
#include "link/upload.h"
#include "storage/records.h"

/* The argument shared with the original tasks and interrupt handlers.
 * Gaps reserve their existing addresses. Recovered code never indexes a gap.
 * Only the prefix through the last field used here is described. */
typedef struct {
    uint8_t before_animation[9];
    uint8_t bank, next_bank;
    uint8_t before_feedback[47];
    uint8_t left, right;
    uint8_t reserved;
    uint8_t wireless_selected;
    uint8_t before_mode[30];
    uint8_t mode;
    uint8_t before_request[4];
    uint8_t mode_request;
    uint8_t before_tick[36];
    uint16_t animation_tick;
    uint8_t before_motion[4];
    MotionReading motion;
    uint8_t before_link[74];
    uint8_t link_state;
    uint8_t before_spi[31];
    volatile BusPhase transfer;
    /* Startup installs one target per slot. The linked factory code tests
     * each slot and calls the corresponding function directly. */
    FrameResult (*report)(void);
    void (*receive)(const Frame *, unsigned);
    uint8_t before_reply[8];
    void (*stage)(const void *, unsigned);
    uint8_t bank_pending;
    uint8_t before_model[3];
    uint8_t model_loaded;
    uint8_t before_flags[43];
    uint32_t flags;
    uint8_t before_connection[16];
    uint8_t connected;
    uint8_t before_mode_flags[11];
    uint32_t mode_flags;
    uint8_t before_select[8];
    void (*on_select)(void);
    uint8_t select_enabled;
    uint8_t before_edge[3];
    uint8_t both_edges;
    uint8_t before_disconnect[59];
    uint8_t disconnect_pending;
    uint8_t before_wired[55];
    uint8_t wired_requested;
    uint8_t before_pending[3];
    uint32_t pending_mode;
    uint8_t before_service[8];
    uint8_t service_requested;
    uint8_t before_history[65];
    MotionHistory history;
    uint8_t before_serial[68];
    uint8_t serial[SERIAL_SIZE];
    uint8_t before_sample[249];
    MainSample sample;
    uint8_t before_blend[28];
    Color blend_end[LED_COUNT], blend_start[LED_COUNT];
    uint8_t before_identity[64];
    ModelRecord identity;
    uint8_t before_pairing[174];
    uint8_t flashplay_pair, flashplay_connect;
    uint8_t before_playback[564];
    Playback playback;
    Color rendered[LED_COUNT];
    LedColor leds[LED_COUNT];
    AnimationMode animation_mode;
    AnimationPhase phase;
    uint8_t before_pattern[2709];
    Pattern active_pattern;
} Controller;

typedef struct {
    uint8_t before_version[4];
    uint16_t main_version;
    uint8_t before_uploads[54];
    Upload animation, colors;
    uint8_t pairing;
    uint32_t display_enabled;
    DisplayState display;
    uint8_t left, right;
} Board;

enum { USB_HOST = 1u << 7, PEER_LINKED = 1u << 13, CONNECT_REQUEST = 1u << 16 };
typedef enum { MODE_SWITCH = 18, MODE_BLUETOOTH, MODE_FLASHPLAY } ControllerMode;

_Static_assert(sizeof(Upload) == 16 && offsetof(Upload, complete) == 12, "PI32 upload");
_Static_assert(offsetof(Upload, next) == 6 && offsetof(Upload, used) == 8, "upload progress");
_Static_assert(sizeof(Controller) == 5000 && offsetof(Controller, mode) == 92, "controller");
_Static_assert(offsetof(Controller, transfer) == 256 && offsetof(Controller, stage) == 276,
               "SPI gates");
_Static_assert(offsetof(Controller, report) == 260 && offsetof(Controller, receive) == 264,
               "SPI callbacks");
_Static_assert(offsetof(Controller, on_select) == 372 &&
                   offsetof(Controller, select_enabled) == 376 &&
                   offsetof(Controller, both_edges) == 380,
               "chip select");
_Static_assert(offsetof(Controller, flags) == 328 && offsetof(Controller, connected) == 348,
               "link");
_Static_assert(offsetof(Controller, left) == 58 && offsetof(Controller, wireless_selected) == 61,
               "feedback");
_Static_assert(offsetof(Controller, mode_request) == 97 && offsetof(Controller, link_state) == 224,
               "mode");
_Static_assert(offsetof(Controller, model_loaded) == 284 && offsetof(Controller, mode_flags) == 360,
               "flags");
_Static_assert(offsetof(Controller, disconnect_pending) == 440 &&
                   offsetof(Controller, wired_requested) == 496,
               "requests");
_Static_assert(offsetof(Controller, service_requested) == 512 &&
                   offsetof(Controller, flashplay_pair) == 1326,
               "service");
_Static_assert(offsetof(Controller, pending_mode) == 500, "mode request");
_Static_assert(offsetof(Controller, motion) == 140 && offsetof(Controller, history) == 578,
               "motion");
_Static_assert(offsetof(Controller, serial) == 682 && offsetof(Controller, sample) == 944, "Main");
_Static_assert(offsetof(Controller, animation_tick) == 134 &&
                   offsetof(Controller, bank_pending) == 280,
               "animation");
_Static_assert(offsetof(Controller, blend_end) == 996 && offsetof(Controller, blend_start) == 1026,
               "interpolation");
_Static_assert(offsetof(Controller, playback) == 1892 && offsetof(Controller, rendered) == 1898,
               "playback");
_Static_assert(offsetof(Controller, leds) == 1928 && offsetof(Controller, animation_mode) == 1960,
               "LEDs");
_Static_assert(offsetof(Controller, phase) == 1964 && offsetof(Controller, active_pattern) == 4677,
               "active pattern");
_Static_assert(offsetof(Controller, identity) == 1120, "model cache");
_Static_assert(sizeof(Board) == 108 && offsetof(Board, main_version) == 4, "board");
_Static_assert(offsetof(Board, animation) == 60 && offsetof(Board, colors) == 76, "uploads");
_Static_assert(offsetof(Board, pairing) == 92 && offsetof(Board, display) == 100, "status");
_Static_assert(offsetof(Board, left) == 105 && offsetof(Board, right) == 106, "feedback");

/* These are linker symbols until the full RAM layout has owners. */
extern Controller controller;
extern Board board;
extern ModeRecord next_mode;

#endif
