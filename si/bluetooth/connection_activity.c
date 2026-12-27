#include "bluetooth/radio_link.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/exchange.h"

static RadioLink *activity_link(RadioActivity *activity)
{
    return (RadioLink *)((uint8_t *)activity - offsetof(RadioLink, activity));
}

static unsigned resume_connection(RadioActivity *activity)
{
    RadioLink *link = activity_link(activity);
    link->state = 2;
    RadioFrame *frame = link->frame;
    if (frame_clock_offset(frame) & 1)
        radio_frame_select(frame, 1);
    else
        radio_frame_select(frame, 0);
    return 0;
}

static unsigned pause_connection(RadioActivity *activity)
{
    RadioLink *link = activity_link(activity);
    if (!link->test && link->state != 3) {
        link->state = 3;
        radio_frame_suspend(link->frame);
    }
    return 0;
}

const ActivityOps connection_ops = {resume_connection, pause_connection};
