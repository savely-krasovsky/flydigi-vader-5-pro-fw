#include "link/frame.h"
#include "reconstruction/ram.h"
#include <string.h>

#pragma code_seg(".text.buttons_trigger")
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
    uint8_t sum = 0;
    if (body)
        for (uint8_t i = 0; i < FRAME_SIZE - 3; i++)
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
    if (!controller.stage)
        return FRAME_UNAVAILABLE;
    frame_stage(frame, sizeof *frame);
    return FRAME_OK;
}

#pragma code_seg()
