#ifndef SI_BLUETOOTH_CONTROLLER_H
#define SI_BLUETOOTH_CONTROLLER_H

#include "bluetooth/worker.h"
#include "bluetooth/packet_pool.h"

typedef struct {
    const void *configuration;
    void *memory;
    PacketPool *commands, *events;
    struct HciService *services;
    uint8_t flow_control[4];
    Worker worker;
} HciController;

typedef struct {
    uint16_t length;
    uint8_t bytes[];
} HciRequest;

_Static_assert(sizeof(HciController) == 48 && offsetof(HciController, commands) == 8 &&
                   offsetof(HciController, worker) == 24,
               "HCI controller");
_Static_assert(offsetof(HciRequest, bytes) == 2, "HCI command prefix");

extern HciController hci_controller;
extern WorkerGroup controller_workers;
extern volatile uint8_t controller_pending;

void controller_prepare(void);
void controller_start_layers(void);
void controller_receive(unsigned type, const uint8_t *packet, unsigned size);
void controller_route_acl(const uint8_t *packet, unsigned size);

#endif
