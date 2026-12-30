/* The frames for Main: the header, the sum and what is staged for the bus. */
#include "link/bus.h"
#include "link/frame.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Whether the driver of the bus has started. */
static bool started;

static Frame staged;

Frame *bus_staged(void)
{
    return &staged;
}

bool bus_started(void)
{
    return started;
}

static void check_header(void)
{
    Frame frame;
    memset(&frame, 0xff, sizeof frame);
    frame_init(&frame, DISPLAY);
    const uint8_t *bytes = (const uint8_t *)&frame;
    assert(bytes[0] == SYNC_FIRST && bytes[1] == SYNC_SECOND);
    assert(frame.command == DISPLAY && frame.size == FRAME_SIZE);
    for (unsigned i = 4; i < sizeof frame; ++i)
        assert(bytes[i] == 0);
    frame_init(NULL, DISPLAY);
}

static void check_send(void)
{
    Frame frame;
    frame_init(&frame, EXCHANGE);
    memset((uint8_t *)&frame + 4, 0xf0, FRAME_SIZE - 5);

    started = false;
    assert(frame_send(NULL) == FRAME_UNAVAILABLE);
    assert(frame_send(&frame) == FRAME_UNAVAILABLE);

    /* The bus takes frames once its driver has started. */
    started = true;
    assert(frame_send(&frame) == FRAME_OK);
    assert(!memcmp(bus_staged(), &frame, sizeof frame));

    /* The sum covers everything between the sync bytes and itself. */
    const uint8_t *bytes = (const uint8_t *)bus_staged();
    uint8_t sum = 0;
    for (unsigned i = 2; i < FRAME_SIZE - 1; ++i)
        sum += bytes[i];
    assert(bytes[FRAME_SIZE - 1] == sum);
    assert(frame_checksum(NULL) == 0);
}

static void check_bounds(void)
{
    uint8_t data[2 * FRAME_SIZE];
    memset(data, 0x11, sizeof data);
    memset(bus_staged(), 0, sizeof(Frame));
    frame_stage(data, 3);
    const uint8_t *bytes = (const uint8_t *)bus_staged();
    assert(bytes[2] == 0x11 && bytes[3] == 0);

    /* The sanitizer watches the end of the buffer. */
    frame_stage(data, sizeof data);
    assert(!memcmp(bus_staged(), data, sizeof(Frame)));
    memset(data, 0x22, sizeof data);
    frame_stage(NULL, FRAME_SIZE);
    frame_stage(data, 0);
    assert(bytes[0] == 0x11);
}

int main(void)
{
    check_header();
    check_send();
    check_bounds();
    puts("Frame header, sum and staging passed");
}
