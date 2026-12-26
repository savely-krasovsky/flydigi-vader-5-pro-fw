#ifndef SI_STARTUP_H
#define SI_STARTUP_H

#include "reconstruction/initial.h"
#include "bluetooth/att_packet.h"
#include "bluetooth/sniff_window.h"
#include "lighting/patterns.h"
#include "link/board.h"
#include "profile/mapping.h"
#include "storage/user_config.h"
#include "system/event_dispatch.h"

/* The linker keeps these writable objects together in the RAM load image.
 * Each subsystem owns the initial value of its corresponding member. */
typedef struct {
    RuntimeState runtime;
    SniffWindow window;
    Board board;
    VersionReply version;
    EventDispatcher events;
    BluetoothSettings bluetooth;
    Mapping mapping;
    Pattern patterns[BANK_COUNT];
} StartupData;

_Static_assert(offsetof(StartupData, window) == 48 && offsetof(StartupData, board) == 60 &&
                   offsetof(StartupData, version) == 108 && offsetof(StartupData, events) == 128 &&
                   offsetof(StartupData, bluetooth) == 164 &&
                   offsetof(StartupData, mapping) == 213 && offsetof(StartupData, patterns) == 1113,
               "BR23 initialized data");

extern StartupData startup;

#endif
