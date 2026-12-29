#include "apps/gamepad/link/command.h"
#include "apps/gamepad/link/board_state.h"
#include "apps/gamepad/link/display.h"
#include "apps/gamepad/link/exchange.h"
#include "apps/gamepad/link/frame.h"
#include "apps/gamepad/link/identity.h"
#include "apps/gamepad/link/mode.h"
#include "apps/gamepad/link/upload.h"
#include <stdbool.h>

void command_ack(Command command, uint8_t value)
{
    Frame reply;
    frame_init(&reply, command);
    reply.result = value;
    frame_send(&reply);
}

/* Use the command selected at dispatch. SI reloads the chunk index
 * only after the completion callback has returned. */
static bool accepted(UploadResult result)
{
    return result == UPLOAD_MORE || result == UPLOAD_COMPLETE;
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
            command_ack(SELECT, 1);
            mode_select(frame->select.group, frame->select.action);
            break;
        case PAIR:
            command_ack(PAIR, 1);
            if (frame->pair == ACTION_PAIR)
                mode_pair();
            break;
        case IDENTIFY:
            identity_receive(frame);
            break;
        case EXCHANGE:
            exchange_receive(frame->sample);
            break;
        case ANIMATION:
            if (accepted(upload_append(&board.animation, &frame->chunk)))
                command_ack(ANIMATION, frame->chunk.index);
            else
                command_ack(ANIMATION, REJECTED_INDEX);
            break;
        case DISPLAY:
            display_receive(&frame->display);
            break;
        case COLORS:
            if (accepted(upload_append(&board.colors, &frame->chunk)))
                command_ack(COLORS, frame->chunk.index);
            else
                command_ack(COLORS, REJECTED_INDEX);
            break;
        default:
            break;
    }
}
