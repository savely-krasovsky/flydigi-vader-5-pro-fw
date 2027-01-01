#include "link/frame.h"
#include "link/bus.h"
#include <string.h>

void frame_init(Frame *frame, Command command)
{
    if (!frame)
        return;
    memset(frame, 0, sizeof *frame);
    frame->sync[0] = SYNC_FIRST;
    frame->sync[1] = SYNC_SECOND;
    frame->command = command;
    frame->size = FRAME_SIZE;
}

static uint8_t sum_bytes(const uint8_t *bytes, unsigned count)
{
    uint8_t sum = 0;
    for (unsigned i = 0; i < count; i++)
        sum += bytes[i];
    return sum;
}

/* The sum starts at command and includes the entire unused tail. */
uint8_t frame_checksum(const uint8_t *body)
{
    return body ? sum_bytes(body, offsetof(Frame, checksum) - offsetof(Frame, command)) : 0;
}

void frame_stage(const void *frame, unsigned length)
{
    if (frame && length)
        memcpy(bus_staged(), frame, length > FRAME_SIZE ? FRAME_SIZE : length);
}

/* The payload was cleared by frame_init and then written only in its first
 * bytes, whose count the caller passes. The zeros after them add nothing to
 * the sum, so it stops there: the chip-select interrupt sends the report
 * through here, and Main starts to clock it out a fixed time after chip
 * select. */
FrameResult frame_send(Frame *frame, unsigned payload)
{
    if (!frame)
        return FRAME_UNAVAILABLE;
    if (payload > sizeof frame->payload)
        payload = sizeof frame->payload;
    frame->checksum = sum_bytes((const uint8_t *)frame + offsetof(Frame, command),
                                offsetof(Frame, payload) - offsetof(Frame, command) + payload);
    if (!bus_started())
        return FRAME_UNAVAILABLE;
    frame_stage(frame, sizeof *frame);
    return FRAME_OK;
}
