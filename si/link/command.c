#include "link/command.h"
#include "link/display.h"
#include "link/exchange.h"
#include "link/frame.h"
#include "link/identity.h"
#include "link/mode.h"
#include "link/upload.h"
#include "link/board.h"
#include "driver/board_power.h"
#include "reconstruction/ram.h"

void command_ack(Command command, uint8_t value)
{
    Frame reply;
    frame_init(&reply, command);
    reply.result = value;
    frame_send(&reply);
}

static void mode_select(Group group, Action action)
{
    switch (group) {
        case GROUP_SWITCH:
        case GROUP_BLUETOOTH:
        case GROUP_FLASHPLAY:
            if (action == ACTION_CONNECT || action == ACTION_PAIR)
                select_wireless(group, action == ACTION_CONNECT ? PENDING_CONNECT : PENDING_PAIR);
            break;
        case GROUP_SERVICE:
            if (controller.flags & USB_HOST)
                board_boot_service();
            break;
        case GROUP_WIRED:
            if (controller.input_power)
                controller.wired_requested = 1;
            break;
    }
}

static void upload(Command command, Upload *transfer, const Chunk *chunk)
{
    UploadResult result = upload_append(transfer, chunk);
    /* The command comes from dispatch. SI reads the index after the callback. */
    command_ack(command, result == UPLOAD_REJECTED ? REJECTED_INDEX : chunk->index);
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
            exchange_receive(frame);
            break;
        case ANIMATION:
            upload(ANIMATION, &board.animation, &frame->chunk);
            break;
        case DISPLAY:
            display_receive(&frame->display);
            break;
        case COLORS:
            upload(COLORS, &board.colors, &frame->chunk);
            break;
    }
}
