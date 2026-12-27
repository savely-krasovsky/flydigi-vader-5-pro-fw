#include "usb/mass.h"
#include "reconstruction/ram.h"
#include "system/mutex.h"
#include "system/semaphore.h"
#include "system/task.h"

/* The mass-storage task receives up to sixteen words. The stop
 * message carries a semaphore for acknowledging task shutdown. */
typedef union {
    uint32_t words[16];
    struct {
        uint32_t type, command;
        MassPayload payload;
    };
} MassInbox;

_Static_assert(sizeof(MassInbox) == 64 && offsetof(MassInbox, command) == 4 &&
                   offsetof(MassInbox, payload) == 8,
               "USB mass-storage task message");

void mass_task(void)
{
    MassInbox message;
    for (;;) {
        if (application_wait(message.words) != MESSAGE_RECEIVED || message.type != MESSAGE_USER)
            continue;
        switch (message.command) {
            case MASS_COMMAND:
                mutex_lock(&controller.mass_lock, 0);
                mass_execute(&message.payload);
                mutex_unlock(&controller.mass_lock);
                break;
            case MASS_STOP:
                semaphore_post(message.payload.stopped);
                for (;;)
                    task_delay(10000);
        }
    }
}
