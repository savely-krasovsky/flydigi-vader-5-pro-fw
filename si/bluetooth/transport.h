#ifndef SI_BLUETOOTH_TRANSPORT_H
#define SI_BLUETOOTH_TRANSPORT_H

#include "bluetooth/hci.h"
#include "kernel/buffer.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t event, length;
    uint8_t parameters[256];
} HciEvent;

_Static_assert(sizeof(HciEvent) == 258 && offsetof(HciEvent, parameters) == 2, "HCI event packet");

enum { HOST_EVENT = 0x400001, HOST_ACL = 0x400002 };

/* ACL ownership crosses the task boundary as two PI32v2 words. The
 * transport narrows the byte count to 16 bits before posting the word. */
typedef struct {
    uint8_t *packet;
    uint32_t length;
} HostAcl;

_Static_assert(sizeof(HostAcl) == 8 && offsetof(HostAcl, length) == 4, "H4 ACL mailbox arguments");

typedef struct {
    void *memory;
    BufferPool *events;
    uint8_t state, command;
} HciHost;

typedef struct {
    const char *name;
    void (*init)(const void *config);
    int (*open)(void);
    int (*close)(void);
    void (*set_sender)(HciSend send);
    int (*can_send)(uint8_t type);
    int (*write)(unsigned type, const uint8_t *packet, unsigned size);
    int (*set_baud)(uint32_t rate);
    void (*reset)(void);
    void (*sco_config)(uint16_t voice, int links);
} HciTransport;

_Static_assert(sizeof(HciHost) == 12 && offsetof(HciHost, command) == 9, "HCI host");
_Static_assert(sizeof(HciTransport) == 40 && offsetof(HciTransport, write) == 24,
               "HCI transport callbacks");

extern const HciTransport h4_controller;
extern const HciTransport *hci_transport;
/* HCI commands and ACL frames use the sender supplied by the transport. */
extern HciSend send_packet;
void transport_send(unsigned type, const uint8_t *data, unsigned size);
void hci_event(unsigned event, const char *format, ...);
void lmp_emit_event(unsigned event, const char *format, ...);
void hci_command_complete(unsigned opcode, const char *format, ...);

void mode_change(unsigned mode, unsigned handle, unsigned interval);

#endif
