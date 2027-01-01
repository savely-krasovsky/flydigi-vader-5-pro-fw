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

/* The sum that Main checks: everything between the sync bytes and itself. */
static uint8_t whole_sum(const Frame *frame)
{
    const uint8_t *bytes = (const uint8_t *)frame;
    uint8_t sum = 0;
    for (unsigned i = 2; i < FRAME_SIZE - 1; ++i)
        sum += bytes[i];
    return sum;
}

static void check_send(void)
{
    Frame frame;
    frame_init(&frame, EXCHANGE);

    started = false;
    assert(frame_send(NULL, 0) == FRAME_UNAVAILABLE);
    assert(frame_send(&frame, 0) == FRAME_UNAVAILABLE);

    /* The bus takes frames once its driver has started. Whatever part of the
     * payload is written, the staged frame carries the sum of all of it. */
    started = true;
    for (unsigned used = 0; used <= sizeof frame.payload; ++used) {
        frame_init(&frame, EXCHANGE);
        memset(frame.payload, 0xa7, used);
        memset(bus_staged(), 0, sizeof(Frame));
        assert(frame_send(&frame, used) == FRAME_OK);
        assert(!memcmp(bus_staged(), &frame, sizeof frame));
        assert(bus_staged()->checksum == whole_sum(&frame));
        assert(frame_checksum((const uint8_t *)&frame + 2) == frame.checksum);
    }

    /* A length past the payload is the whole payload. */
    frame_init(&frame, EXCHANGE);
    memset(frame.payload, 0x5c, sizeof frame.payload);
    assert(frame_send(&frame, 2 * FRAME_SIZE) == FRAME_OK);
    assert(bus_staged()->checksum == whole_sum(&frame));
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
