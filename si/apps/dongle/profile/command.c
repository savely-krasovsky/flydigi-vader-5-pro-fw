#include "profile/command.h"
#include "input/sample.h"
#include "lighting/patterns.h"
#include "link/board.h"
#include "link/identity.h"
#include "profile/report.h"
#include "profile/index.h"
#include "profile/mapping.h"
#include <string.h>

enum {
    SET_AXIS_MODE = 0x40,
    SET_OUTPUT = 0x41,
    WRITE_PROFILE = 0x51,
    CLEAR_PROFILE = 0x52,
    APPLY_PROFILE = 0x53,
    SET_FEEDBACK = 0x55,
    READ_PROFILE = 0x5f,
    READ_STATUS = 0xba,
    SET_MOTORS = 0x11,
    PROFILE_DATA = 0xbb,
    PROFILE_DATA_PAGE = 0x30,
    ACKNOWLEDGE = 0xaa,
    ACKNOWLEDGE_OK = 0xcc,
    BLOCK_SIZE = 16,
    BLOCKS_PER_PAGE = 8
};

typedef struct {
    uint8_t command, page, block, data[BLOCK_SIZE], checksum;
} ProfileBlock;

_Static_assert(sizeof(ProfileBlock) == 20 && offsetof(ProfileBlock, data) == 3,
               "Flashplay command");

/* The BR23 compares the command, selector and two reserved zero
 * bytes as one little-endian word in its request frame. */
typedef uint32_t FlashplaySelector;

_Static_assert(sizeof(FlashplaySelector) == 4, "Main serial selector");

typedef struct {
    uint8_t command, selector, reserved[4], major, minor, unused[11], checksum;
} FlashplayVersion;

_Static_assert(sizeof(FlashplayVersion) == 20 && offsetof(FlashplayVersion, major) == 6 &&
                   offsetof(FlashplayVersion, checksum) == 19,
               "Flashplay SI revision");

/* Both read commands send a complete wire block with the checksum
 * in its final byte. They share a byte-addressed response slot. */
typedef uint8_t FlashplayReply[sizeof(ProfileBlock)];

_Static_assert(sizeof(FlashplayVersion) == sizeof(FlashplayReply) &&
                   offsetof(FlashplayVersion, checksum) == offsetof(ProfileBlock, checksum),
               "Flashplay reply layout");

static uint8_t checksum(const uint8_t *data, unsigned length)
{
    uint8_t sum = 0;
    for (unsigned i = 0; i < length; i++)
        sum += data[i];
    return sum;
}

static inline void report_status(const Mapper *mapper, FlashplayState *flashplay)
{
    uint8_t level = sample_battery();
    uint8_t id[] = {0x11, 0x22, 0x33, 0x44};
    flashplay_status(mapper, flashplay, id, level, SI_VERSION >> 8, SI_VERSION & 0xff);
}

_Static_assert(FLASHPLAY_SERIAL_SIZE == SERIAL_SIZE + 3,
               "Flashplay selector, Main serial number and checksum");

static void send_serial(FlashplayState *flashplay, uint8_t serial[FLASHPLAY_SERIAL_SIZE])
{
    /* The reply starts as the request does. */
    static const uint8_t start[FLASHPLAY_SERIAL_SIZE] = {FLASHPLAY_READ_IDENTITY, IDENTITY_SERIAL};
    __builtin_memcpy(serial, start, FLASHPLAY_SERIAL_SIZE);
    memcpy(serial + 2, main_serial(), SERIAL_SIZE);
    serial[FLASHPLAY_SERIAL_SIZE - 1] = checksum(serial, FLASHPLAY_SERIAL_SIZE - 1);
    flashplay_send(flashplay, serial, FLASHPLAY_SERIAL_SIZE);
}

static inline void send_reply(FlashplayState *flashplay, FlashplayReply reply)
{
    reply[offsetof(ProfileBlock, checksum)] = checksum(reply, offsetof(ProfileBlock, checksum));
    flashplay_send(flashplay, reply, sizeof(FlashplayReply));
}

static void send_version(FlashplayState *flashplay)
{
    FlashplayReply reply;
    memset(reply, 0, sizeof reply);
    reply[offsetof(FlashplayVersion, command)] = FLASHPLAY_READ_IDENTITY;
    reply[offsetof(FlashplayVersion, selector)] = IDENTITY_VERSION;
    /* Clear the four selector bytes again after the full packet fill. */
    uint8_t *reserved = reply + offsetof(FlashplayVersion, reserved);
    reserved[0] = reserved[1] = reserved[2] = reserved[3] = 0;
    reply[offsetof(FlashplayVersion, major)] = SI_VERSION >> 8;
    reply[offsetof(FlashplayVersion, minor)] = SI_VERSION & 0xff;
    send_reply(flashplay, reply);
}

static void short_command(Mapper *mapper, FlashplayState *flashplay, const uint8_t *data)
{
    if (data[0] == FLASHPLAY_SET_MODE) {
        flashplay->mapping_mode = data[1] & 1;
        report_status(mapper, flashplay);
    }
    /* Each status request has its own ID slot in the host frame. */
    if (data[0] == READ_STATUS) {
        if (data[1] != FLASHPLAY_STATUS)
            return;
        report_status(mapper, flashplay);
    }
    if (data[0] == FLASHPLAY_READ_IDENTITY) {
        if (data[1] != IDENTITY_VERSION)
            return;
        send_version(flashplay);
    }
    /* Motor updates have no response. */
    if (data[0] == SET_MOTORS) {
        board_set_motors(data[1], data[2]);
    }
}

/* Uploads carry two axes, ten motions, forty buttons and sixty steps
 * followed by the extra slots. The in-memory profile groups slots by type. */
static void upload(Mapping *mapping, unsigned offset, const uint8_t *data)
{
    enum {
        FIRST_AXES = 2,
        FIRST_MOTIONS = 10,
        FIRST_BUTTONS = 40,
        MOTIONS = offsetof(Mapping, axes[FIRST_AXES]),
        BUTTONS = MOTIONS + FIRST_MOTIONS * sizeof(MotionBinding),
        STEPS = BUTTONS + FIRST_BUTTONS * sizeof(ButtonBinding),
        MORE_MOTIONS = STEPS + sizeof mapping->steps,
        MORE_BUTTONS = MORE_MOTIONS + (MOTION_BINDINGS - FIRST_MOTIONS) * sizeof(MotionBinding),
        MORE_AXES = MORE_BUTTONS + (BUTTON_BINDINGS - FIRST_BUTTONS) * sizeof(ButtonBinding),
        UPLOAD_END = MORE_AXES + sizeof(AxisBinding)
    };
    _Static_assert(MOTIONS == 34 && STEPS == 274 && UPLOAD_END == 883, "uploaded profile");
    for (unsigned i = 0; i < BLOCK_SIZE; i++, offset++) {
        unsigned index;
        if (offset < MOTIONS)
            index = offset;
        else if (offset < BUTTONS)
            index = offsetof(Mapping, motion) + offset - MOTIONS;
        else if (offset < STEPS)
            index = offsetof(Mapping, buttons) + offset - BUTTONS;
        else if (offset < MORE_MOTIONS)
            index = offsetof(Mapping, steps) + offset - STEPS;
        else if (offset < MORE_BUTTONS)
            index = offsetof(Mapping, motion[FIRST_MOTIONS]) + offset - MORE_MOTIONS;
        else if (offset < MORE_AXES)
            index = offsetof(Mapping, buttons[FIRST_BUTTONS]) + offset - MORE_BUTTONS;
        else if (offset < UPLOAD_END)
            index = offsetof(Mapping, axes[FIRST_AXES]) + offset - MORE_AXES;
        else
            continue;
        ((uint8_t *)mapping)[index] = data[i];
    }
}

static void send_profile(const Mapping *mapping, FlashplayState *flashplay,
                         const ProfileBlock *block, unsigned offset)
{
    FlashplayReply reply;
    reply[offsetof(ProfileBlock, command)] = PROFILE_DATA;
    reply[offsetof(ProfileBlock, page)] = PROFILE_DATA_PAGE + block->page;
    reply[offsetof(ProfileBlock, block)] = block->block;
    /* The eight pages that can be read hold the beginning of the first
     * pattern after the mapping. */
    uint8_t *data = reply + offsetof(ProfileBlock, data);
    for (unsigned i = 0; i < BLOCK_SIZE; i++, offset++)
        data[i] = offset < sizeof *mapping ? ((const uint8_t *)mapping)[offset]
                                           : patterns_byte(offset - sizeof *mapping);
    /* Profile reads accumulate directly in the checksum field. */
    uint8_t *sum = reply + offsetof(ProfileBlock, checksum);
    *sum = 0;
    for (unsigned i = 0; i < offsetof(ProfileBlock, checksum); ++i)
        *sum += reply[i];
    flashplay_send(flashplay, reply, sizeof reply);
}

/* The place of a block in the profile. */
static unsigned block_offset(const ProfileBlock *block)
{
    return block->page * (BLOCKS_PER_PAGE * BLOCK_SIZE) + block->block * BLOCK_SIZE;
}

static void configure(Mapper *mapper, Mapping *mapping, FlashplayState *flashplay,
                      const ProfileBlock *block)
{
    switch (block->command) {
        case READ_PROFILE:
            if ((block->page | block->block) < BLOCKS_PER_PAGE)
                send_profile(mapping, flashplay, block, block_offset(block));
            return;
        case SET_AXIS_MODE:
            mapping->axis_mode = block->page < ORIENTATIONS ? block->page : ORIENTATION_CLOCKWISE;
            break;
        case SET_OUTPUT:
            mapper->state.output = block->page;
            break;
        case WRITE_PROFILE:
            upload(mapping, block_offset(block), block->data);
            break;
        case CLEAR_PROFILE:
            mapping_clear(mapper, mapping);
            break;
        case APPLY_PROFILE:
            mapping_index(mapper, mapping);
            break;
        case SET_FEEDBACK:
            memcpy(&flashplay->feedback, block->data, sizeof flashplay->feedback);
            break;
        default:
            break;
    }
    uint8_t ack[] = {ACKNOWLEDGE, ACKNOWLEDGE_OK, block->data[BLOCK_SIZE - 1], block->checksum};
    flashplay_send(flashplay, ack, sizeof ack);
}

void flashplay_receive(Mapper *mapper, Mapping *mapping, FlashplayState *flashplay,
                       const uint8_t *value, unsigned length, uint8_t serial[FLASHPLAY_SERIAL_SIZE])
{
    /* The mailbox publishes the low byte. Check the full unsigned
     * count so lengths shorter than the ATT header are rejected.
     * The rest of the local command slot stays untouched. */
    flashplay->length = length;
    memcpy(flashplay->mailbox, value, flashplay->length);

    FlashplaySelector query;
    ProfileBlock block;
    if (length > sizeof block)
        return;
    memcpy(&block, value, length);
    if (!length)
        return;

    if (length <= sizeof query) {
        /* The serial reply precedes the short-command dispatch. */
        if (length == sizeof query) {
            query = FLASHPLAY_READ_IDENTITY | (IDENTITY_SERIAL << 8);
            if (!memcmp(&block, &query, sizeof query))
                send_serial(flashplay, serial);
        }
        short_command(mapper, flashplay, (const uint8_t *)&block);
    }
    if (length == sizeof block &&
        checksum((const uint8_t *)&block, offsetof(ProfileBlock, checksum)) == block.checksum)
        configure(mapper, mapping, flashplay, &block);
}
