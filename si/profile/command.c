#include "profile/report.h"
#include "reconstruction/startup.h"
#include "link/identity.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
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
    IDENTITY_VERSION = 1,
    IDENTITY_SERIAL = 0xa0,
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

_Static_assert(sizeof catalog.profile_serial_reply == FLASHPLAY_SERIAL_SIZE &&
                   FLASHPLAY_SERIAL_SIZE == SERIAL_SIZE + 3,
               "Flashplay selector, Main serial number and checksum");

static uint8_t checksum(const uint8_t *data, unsigned length)
{
    uint8_t sum = 0;
    for (unsigned i = 0; i < length; i++)
        sum += data[i];
    return sum;
}

static inline __attribute__((always_inline)) void report_status(void)
{
    uint8_t level = controller.sample.percent & 15;
    uint8_t id[] = {0x11, 0x22, 0x33, 0x44};
    flashplay_status(id, level, SI_VERSION >> 8, SI_VERSION & 0xff);
}

static void send_serial(uint8_t serial[FLASHPLAY_SERIAL_SIZE])
{
    __builtin_memcpy(serial, catalog.profile_serial_reply, FLASHPLAY_SERIAL_SIZE);
    memcpy(serial + 2, controller.serial, SERIAL_SIZE);
    serial[FLASHPLAY_SERIAL_SIZE - 1] = checksum(serial, FLASHPLAY_SERIAL_SIZE - 1);
    flashplay_send(serial, FLASHPLAY_SERIAL_SIZE);
}

static inline void send_reply(FlashplayReply reply)
{
    reply[offsetof(ProfileBlock, checksum)] = checksum(reply, offsetof(ProfileBlock, checksum));
    flashplay_send(reply, sizeof(FlashplayReply));
}

static void send_version(void)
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
    send_reply(reply);
}

static void short_command(const uint8_t *data)
{
    if (data[0] == FLASHPLAY_SET_MODE) {
        controller.mapping_mode = data[1] & 1;
        report_status();
    }
    /* Each status request has its own ID slot in the host frame. */
    if (data[0] == READ_STATUS) {
        if (data[1] != 0xc0)
            return;
        report_status();
    }
    if (data[0] == FLASHPLAY_READ_IDENTITY) {
        if (data[1] != IDENTITY_VERSION)
            return;
        send_version();
    }
    /* Motor updates have no response. Publish both levels together. */
    if (data[0] == SET_MOTORS) {
        startup.board.left = data[1];
        startup.board.right = data[2];
    }
}

/* Uploads carry two axes, ten motions, forty buttons and sixty steps
 * followed by the extra slots. The in-memory profile groups slots by type. */
static void upload(unsigned offset, const uint8_t *data)
{
    for (unsigned i = 0; i < BLOCK_SIZE; i++, offset++) {
        unsigned index;
        if (offset < 34)
            index = offset;
        else if (offset < 114)
            index = offsetof(Mapping, motion) + offset - 34;
        else if (offset < 274)
            index = offsetof(Mapping, buttons) + offset - 114;
        else if (offset < 754)
            index = offsetof(Mapping, steps) + offset - 274;
        else if (offset < 794)
            index = offsetof(Mapping, motion[10]) + offset - 754;
        else if (offset < 874)
            index = offsetof(Mapping, buttons[40]) + offset - 794;
        else if (offset < 883)
            index = offsetof(Mapping, axes[2]) + offset - 874;
        else
            continue;
        ((uint8_t *)&startup.mapping)[index] = data[i];
    }
}

_Static_assert(offsetof(StartupData, mapping) + 8 * BLOCKS_PER_PAGE * BLOCK_SIZE <=
                   sizeof(StartupData),
               "All eight profile pages lie in the startup image");

static void send_profile(const ProfileBlock *block, unsigned offset)
{
    FlashplayReply reply;
    reply[offsetof(ProfileBlock, command)] = 0xbb;
    reply[offsetof(ProfileBlock, page)] = 0x30 + block->page;
    reply[offsetof(ProfileBlock, block)] = block->block;
    /* The eight-page read window includes the beginning of the first
     * pattern, just past the mapping object in the startup image. */
    memcpy(reply + offsetof(ProfileBlock, data),
           (const uint8_t *)&startup + offsetof(StartupData, mapping) + offset, BLOCK_SIZE);
    /* Profile reads accumulate directly in the checksum field. */
    uint8_t *sum = reply + offsetof(ProfileBlock, checksum);
    *sum = 0;
    for (unsigned i = 0; i < offsetof(ProfileBlock, checksum); ++i)
        *sum += reply[i];
    flashplay_send(reply, sizeof reply);
}

static void configure(const ProfileBlock *block)
{
    switch (__builtin_expect(block->command, WRITE_PROFILE)) {
        case READ_PROFILE: {
            if ((block->page | block->block) >= BLOCKS_PER_PAGE)
                return;
            send_profile(block,
                         block->page * (BLOCKS_PER_PAGE * BLOCK_SIZE) + block->block * BLOCK_SIZE);
            return;
        }
        case SET_AXIS_MODE:
            switch (block->page) {
                case 1:
                case 2:
                case 3:
                    startup.mapping.axis_mode = block->page;
                    break;
                default:
                    startup.mapping.axis_mode = 0;
                    break;
            }
            break;
        case SET_OUTPUT:
            controller.mapping.output = block->page;
            break;
        case WRITE_PROFILE:
            upload(block->page * (BLOCKS_PER_PAGE * BLOCK_SIZE) + block->block * BLOCK_SIZE,
                   block->data);
            break;
        case CLEAR_PROFILE:
            mapping_clear();
            break;
        case APPLY_PROFILE:
            mapping_index();
            break;
        case SET_FEEDBACK:
            memcpy(&controller.feedback, block->data, sizeof controller.feedback);
            break;
    }
    uint8_t ack[] = {0xaa, 0xcc, block->data[BLOCK_SIZE - 1], block->checksum};
    flashplay_send(ack, sizeof ack);
}

void flashplay_command(const uint8_t *value, unsigned length, uint8_t serial[FLASHPLAY_SERIAL_SIZE])
{
    /* The mailbox publishes the low byte. Check the full unsigned
     * count so lengths shorter than the ATT header are rejected.
     * The rest of the local command slot stays untouched. */
    controller.flashplay_length = length;
    memcpy(controller.flashplay_mailbox, value, controller.flashplay_length);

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
                send_serial(serial);
        }
        short_command((const uint8_t *)&block);
    }
    if (length == sizeof block &&
        checksum((const uint8_t *)&block, offsetof(ProfileBlock, checksum)) == block.checksum)
        configure(&block);
}
