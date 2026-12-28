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

typedef struct {
    uint8_t command, selector, reserved[2];
} FlashplaySelector;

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

static inline void report_status(void)
{
    uint8_t level = controller.sample.percent & 15;
    uint8_t id[] = {0x11, 0x22, 0x33, 0x44};
    flashplay_status(id, level, SI_VERSION >> 8, SI_VERSION & 0xff);
}

static void send_serial(uint8_t serial[FLASHPLAY_SERIAL_SIZE])
{
    for (unsigned i = 0; i < FLASHPLAY_SERIAL_SIZE; ++i)
        serial[i] = catalog.profile_serial_reply[i];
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
    if (data[0] == READ_STATUS && data[1] == 0xc0) {
        report_status();
    } else if (data[0] == FLASHPLAY_READ_IDENTITY && data[1] == IDENTITY_VERSION) {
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
        ((uint8_t *)&mapping)[index] = data[i];
    }
}

static void send_profile(const ProfileBlock *block, unsigned offset)
{
    FlashplayReply reply;
    reply[offsetof(ProfileBlock, command)] = 0xbb;
    reply[offsetof(ProfileBlock, page)] = 0x30 + block->page;
    reply[offsetof(ProfileBlock, block)] = block->block;
    /* The read window is eight full pages in native RAM order. */
    memcpy(reply + offsetof(ProfileBlock, data), (const void *)((uintptr_t)&mapping + offset),
           BLOCK_SIZE);
    send_reply(reply);
}

static void configure(const ProfileBlock *block)
{
    unsigned offset = (block->page * BLOCKS_PER_PAGE + block->block) * BLOCK_SIZE;
    switch (block->command) {
        case SET_AXIS_MODE:
            mapping.axis_mode = block->page <= 3 ? block->page : 0;
            break;
        case SET_OUTPUT:
            controller.mapping.output = block->page;
            break;
        case WRITE_PROFILE:
            upload(offset, block->data);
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
        case READ_PROFILE: {
            if (block->page >= 8 || block->block >= BLOCKS_PER_PAGE)
                return;
            send_profile(block, offset);
            return;
        }
    }
    uint8_t ack[] = {0xaa, 0xcc, block->data[BLOCK_SIZE - 1], block->checksum};
    flashplay_send(ack, sizeof ack);
}

void flashplay_command(const uint8_t *value, uint16_t length, uint8_t serial[FLASHPLAY_SERIAL_SIZE])
{
    /* The mailbox publishes a byte count. The local command uses the
     * full length and leaves the rest of its stack slot untouched. */
    controller.flashplay_length = length;
    memcpy(controller.flashplay_mailbox, value, controller.flashplay_length);

    FlashplaySelector query;
    ProfileBlock block;
    if (length > sizeof block)
        return;
    memcpy(&block, value, length);
    if (!length)
        return;

    /* The four-byte serial request is compared as a complete record
     * before the host dispatches individual short commands. */
    if (length == sizeof query) {
        query =
            (FlashplaySelector){.command = FLASHPLAY_READ_IDENTITY, .selector = IDENTITY_SERIAL};
        if (!memcmp(&block, &query, sizeof query))
            send_serial(serial);
    }

    /* Keep the two length tests independent. In the BR23 build the
     * short motor command ends in one conditional block, so a pending
     * SPI interrupt cannot sample the two levels halfway through. */
    if (length <= sizeof query)
        short_command((const uint8_t *)&block);
    if (length == sizeof block &&
        checksum((const uint8_t *)&block, offsetof(ProfileBlock, checksum)) == block.checksum)
        configure(&block);
}
