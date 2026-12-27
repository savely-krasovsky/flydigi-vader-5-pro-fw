#ifndef SI_EVENT_H
#define SI_EVENT_H

#include <stddef.h>
#include <stdint.h>

enum {
    EVENT_KEY = 1,
    EVENT_DEVICE = 4,
    EVENT_BLUETOOTH = 16,
    SOURCE_SD0 = 0x53443000,
    SOURCE_SD1 = 0x53443100,
    SOURCE_OTG = 0x4f544700,
    SOURCE_CHARGER = 0x43484700,
    SOURCE_TWS = 0x54575300,
    SOURCE_CONTROLLER = 0x43545200
};

enum { OTG_CONNECT = 2, OTG_DISCONNECT };

typedef struct {
    uint8_t code;
    int value;
} DeviceEvent;

/* Key producers and device producers publish the same leading fields.
 * The ring always carries the full twenty bytes, even for a short key. */
typedef union {
    struct {
        uint8_t type, consumed;
        uint32_t source;
        union {
            DeviceEvent device;
            uint8_t payload[12];
        };
    };
    struct {
        uint8_t type, consumed;
        uint32_t source;
        uint8_t origin, action, value;
    } key;
} SystemEvent;

_Static_assert(sizeof(DeviceEvent) == 8 && offsetof(SystemEvent, source) == 4 &&
                   offsetof(SystemEvent, device) == 8 && sizeof(SystemEvent) == 20,
               "device event");
_Static_assert(offsetof(SystemEvent, key.origin) == 8 && offsetof(SystemEvent, key.action) == 9 &&
                   offsetof(SystemEvent, key.value) == 10,
               "key event");

typedef void (*EventHandler)(SystemEvent *, void *);

int event_start(void);
void event_register(uint8_t priority, EventHandler callback);
void event_task(void);
int event_queue_create(void);
void event_post(const SystemEvent *event);

#endif
