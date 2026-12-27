#include "bluetooth/le_queue.h"
#include "bluetooth/packet_pool.h"

/* Save the next descriptor before detaching the current one. The packet
 * pool can reuse its link during release. */
void le_queue_clear(ListHead *queue)
{
    ListHead *first = queue->next;
    while (first != queue) {
        ListHead *next = first->next;
        packet_release(le_unlink(first));
        first = next;
    }
}
