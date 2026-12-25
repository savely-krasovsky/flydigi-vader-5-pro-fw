#include "link/command.h"
#include "link/display.h"
#include "link/exchange.h"
#include "link/frame.h"
#include "link/identity.h"
#include "link/mode.h"
#include "link/upload.h"
#include "reconstruction/ram.h"

static void upload(const Frame *frame, Upload *transfer)
{
    UploadResult result = upload_append(transfer, &frame->chunk);
    frame_ack(frame->command, result == UPLOAD_REJECTED ? REJECTED_INDEX : frame->chunk.index);
}

void command_receive(const Frame *frame, unsigned length)
{
    if (!frame || length != sizeof *frame || frame->sync[0] != SYNC_FIRST ||
        frame->sync[1] != SYNC_SECOND || frame->size != FRAME_SIZE)
        return;
    if (frame_checksum((const uint8_t *)frame + offsetof(Frame, command)) != frame->checksum)
        return;

    switch (frame->command) {
        /* SELECT and PAIR acknowledge even actions that have no effect. */
        case SELECT:
            frame_ack(SELECT, 1);
            mode_select(frame->select.group, frame->select.action);
            break;
        case PAIR:
            frame_ack(PAIR, 1);
            if (frame->pair == ACTION_PAIR)
                mode_pair();
            break;
        case IDENTIFY:
            identity_receive(frame);
            break;
        case EXCHANGE:
            exchange_receive(frame);
            break;
        case ANIMATION:
            upload(frame, &board.animation);
            break;
        case DISPLAY:
            display_receive(&frame->display);
            break;
        case COLORS:
            upload(frame, &board.colors);
            break;
    }
}
