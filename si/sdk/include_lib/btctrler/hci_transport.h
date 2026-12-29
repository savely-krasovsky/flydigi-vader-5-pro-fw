#ifndef SI_HCI_TRANSPORT_H
#define SI_HCI_TRANSPORT_H

#include <stdint.h>

/* SI registers an in-process H4 transport. The last three callbacks are
 * unused on the gamepad. */
typedef struct {
    const char *name;
    void (*init)(const void *config);
    int (*open)(void);
    int (*close)(void);
    void (*register_packet_handler)(void (*handler)(int, const uint8_t *, int));
    int (*can_send_packet_now)(uint8_t type);
    int (*send_packet)(int type, const uint8_t *packet, int size);
    int (*set_baudrate)(uint32_t rate);
    void (*reset_link)(void);
    void (*set_sco_config)(uint16_t voice, int links);
} hci_transport_t;

#endif
