#include "bt/task.h"
#include "btstack/host.h"
#include "kernel/message.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
/* The vendor HCI header redefines offsetof. Keep it after the kernel types. */
#include "btstack/hci.h"
#include "system/os/os_api.h"

enum { HOST_EVENT = 0x400001, HOST_ACL = 0x400002, HOST_START = 0x400004, HOST_STOP = 0x400005 };

/* The arguments of HOST_ACL. The host task releases the packet. */
typedef struct {
    uint8_t *packet;
    uint32_t length;
} HostAcl;

_Static_assert(sizeof(HostAcl) == 8 && __builtin_offsetof(HostAcl, length) == 4,
               "H4 ACL mailbox arguments");

/* HOST_EVENT and HOST_START have no argument. */
typedef union {
    uint32_t words[8];
    struct {
        uint32_t type;
        union {
            HostAcl acl;
            Semaphore *stop;
        };
    };
} HostInbox;

_Static_assert(sizeof(HostInbox) == 32 && __builtin_offsetof(HostInbox, acl) == 4 &&
                   __builtin_offsetof(HostInbox, stop) == 4,
               "Host task inbox");

/* Host and controller are tasks on the same CPU. An event is often on the stack
 * of its sender, so it is copied. An ACL packet changes its owner. */
int h4_write(int type, const uint8_t *packet, int size)
{
    uint16_t length = size;
    switch ((uint8_t)type) {
        case HCI_EVENT_PACKET:
            host_queue_event(packet, length);
            os_taskq_post_type(stack_name, HOST_EVENT, 0, NULL);
            break;
        case HCI_ACL_DATA_PACKET: {
            int acl[] = {(intptr_t)packet, length};
            os_taskq_post_type(stack_name, HOST_ACL, sizeof acl / sizeof acl[0], acl);
            break;
        }
        default:
            break;
    }
    return 0;
}

void host_start(void)
{
    os_taskq_post_type(stack_name, HOST_START, 0, NULL);
}

void host_task(void *arg)
{
    (void)arg;
    enum { STOP_TICKS = 10000 };
    HostInbox message;
    for (;;) {
        if (task_wait(message.words) != MESSAGE_RECEIVED)
            continue;
        switch (message.type) {
            case HOST_START:
                host_open();
                break;
            case HOST_EVENT:
                host_receive_event();
                break;
            case HOST_ACL:
                host_receive_acl(message.acl.packet, message.acl.length);
                break;
            case HOST_STOP:
                semaphore_post(message.stop);
                /* The task that asked for the stop deletes this one. */
                os_time_dly(STOP_TICKS);
                break;
            default:
                break;
        }
    }
}
