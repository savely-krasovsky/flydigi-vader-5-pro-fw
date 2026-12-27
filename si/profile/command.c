#include "profile/report.h"
#include "link/board.h"
#include "link/identity.h"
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
    READ_IDENTITY = 0xa5,
    SET_MODE = 0xac,
    READ_STATUS = 0xba,
    SET_MOTORS = 0x11,
    BLOCK_SIZE = 16,
    BLOCKS_PER_PAGE = 8
};

typedef struct {
    uint8_t command, page, block, data[BLOCK_SIZE], checksum;
} ProfileBlock;

_Static_assert(sizeof(ProfileBlock) == 20 && offsetof(ProfileBlock, data) == 3,
               "Flashplay command");

static const uint8_t profile_serial_reply[16] = {READ_IDENTITY, 0xa0};

static uint8_t checksum(const uint8_t *data, unsigned length)
{
    uint8_t sum = 0;
    for (unsigned i = 0; i < length; i++)
        sum += data[i];
    return sum;
}

void flashplay_status(const uint8_t *id, uint8_t level, uint8_t major, uint8_t minor)
{
    uint8_t reply[] = {SET_MODE,
                       0xc0,
                       id[0],
                       id[1],
                       id[2],
                       id[3],
                       0xff,
                       0xff,
                       level,
                       0,
                       !!controller.mapping_mode,
                       1,
                       controller.mapping.output,
                       0x82,
                       0x69,
                       0,
                       major,
                       minor,
                       0xfd,
                       0x10};
    flashplay_send(reply, sizeof reply);
}

static inline void report_status(void)
{
    uint8_t level = controller.sample.percent & 15;
    uint8_t id[] = {0x11, 0x22, 0x33, 0x44};
    flashplay_status(id, level, SI_VERSION >> 8, SI_VERSION & 0xff);
}

static void command(const uint8_t *data, unsigned length)
{
    /* The four-byte serial request is compared as a complete record
     * before the host dispatches individual short commands. */
    uint8_t query[] = {READ_IDENTITY, 0xa0, 0, 0};
    if (length == sizeof query && !memcmp(data, query, sizeof query)) {
        uint8_t reply[sizeof profile_serial_reply];
        for (unsigned i = 0; i < sizeof reply; ++i)
            reply[i] = profile_serial_reply[i];
        memcpy(reply + 2, controller.serial, SERIAL_SIZE);
        reply[15] = checksum(reply, 15);
        flashplay_send(reply, sizeof reply);
    }

    if (data[0] == SET_MODE) {
        controller.mapping_mode = data[1] & 1;
        report_status();
    }
    if (data[0] == READ_STATUS && data[1] == 0xc0)
        report_status();
    if (data[0] == READ_IDENTITY && data[1] == 1) {
        uint8_t version[20] = {READ_IDENTITY, 1, [6] = SI_VERSION >> 8, SI_VERSION & 0xff};
        version[19] = checksum(version, 19);
        flashplay_send(version, sizeof version);
    }
    if (data[0] == SET_MOTORS) {
        board.left = data[1];
        board.right = data[2];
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
            ProfileBlock reply = {0xbb, 0x30 + block->page, block->block, {0}, 0};
            /* The read window is eight full pages in native RAM order. */
            memcpy(reply.data, (const void *)((uintptr_t)&mapping + offset), BLOCK_SIZE);
            reply.checksum = checksum((const uint8_t *)&reply, sizeof reply - 1);
            flashplay_send((const uint8_t *)&reply, sizeof reply);
            return;
        }
    }
    uint8_t ack[] = {0xaa, 0xcc, block->data[BLOCK_SIZE - 1], block->checksum};
    flashplay_send(ack, sizeof ack);
}

void flashplay_command(const uint8_t *value, unsigned length)
{
    controller.flashplay_length = length;
    memcpy(controller.flashplay_mailbox, value, length);
    if (!length || length > sizeof(ProfileBlock))
        return;
    ProfileBlock block = {.command = 0};
    memcpy(&block, value, length);
    if (length <= 4)
        command((const uint8_t *)&block, length);
    else if (length == sizeof block &&
             checksum((const uint8_t *)&block, offsetof(ProfileBlock, checksum)) == block.checksum)
        configure(&block);
}
