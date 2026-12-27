#include "profile/report.h"
#include "reconstruction/ram.h"

const uint8_t profile_serial_reply[16] = {FLASHPLAY_READ_IDENTITY, 0xa0};

void flashplay_status(const uint8_t *id, uint8_t level, uint8_t major, uint8_t minor)
{
    uint8_t reply[] = {FLASHPLAY_SET_MODE,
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
