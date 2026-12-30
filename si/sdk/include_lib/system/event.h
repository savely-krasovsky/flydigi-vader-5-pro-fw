#ifndef SI_EVENT_H
#define SI_EVENT_H

#include <stddef.h>
#include <stdint.h>

enum {
    EVENT_KEY = 1,
    EVENT_DEVICE = 4,
    EVENT_BLUETOOTH = 16,
    SYS_ALL_EVENT = 0xff,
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

/* SI uses a u8 event type where AC63 0.4.0 uses u16. The queue copies
 * all 20 bytes, including the padding and the unused payload. */
typedef struct sys_event {
    uint8_t type, consumed;
    uint32_t source;
    union {
        DeviceEvent device;
        uint8_t payload[12];
        struct {
            uint8_t origin, action, value;
        } key;
    };
} SystemEvent;

_Static_assert(sizeof(SystemEvent) == 20 && offsetof(SystemEvent, consumed) == 1 &&
                   offsetof(SystemEvent, source) == 4 && offsetof(SystemEvent, payload) == 8,
               "SI system event");
_Static_assert(sizeof(DeviceEvent) == 8 && offsetof(SystemEvent, device) == 8 &&
                   offsetof(SystemEvent, device.value) == 12,
               "device event");
_Static_assert(offsetof(SystemEvent, key.origin) == 8 && offsetof(SystemEvent, key.action) == 9 &&
                   offsetof(SystemEvent, key.value) == 10,
               "key event");

typedef void (*EventHandler)(SystemEvent *, void *);

uint16_t register_sys_event_handler(int type, uint8_t priority, void *context,
                                    EventHandler callback);
void event_task(void *arg);
void event_post(const SystemEvent *event);

#endif
