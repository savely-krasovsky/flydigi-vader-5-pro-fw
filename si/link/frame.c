#include "link/frame.h"
#include "reconstruction/ram.h"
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

/* The sum starts at command and includes the entire unused tail. */
uint8_t frame_checksum(const uint8_t *body)
{
    unsigned sum = 0;
    if (body)
        for (unsigned i = 0; i < FRAME_SIZE - 3; i++)
            sum += body[i];
    return sum;
}

void frame_stage(const void *frame, unsigned length)
{
    if (frame && length)
        memcpy(&main_tx, frame, length > FRAME_SIZE ? FRAME_SIZE : length);
}

FrameResult frame_send(Frame *frame)
{
    if (!frame)
        return FRAME_UNAVAILABLE;
    frame->checksum = frame_checksum((const uint8_t *)frame + offsetof(Frame, command));
    if (!controller.reply_enabled)
        return FRAME_UNAVAILABLE;
    frame_stage(frame, sizeof *frame);
    return FRAME_OK;
}

void frame_ack(Command command, uint8_t value)
{
    Frame reply;
    frame_init(&reply, command);
    reply.result = value;
    frame_send(&reply);
}
