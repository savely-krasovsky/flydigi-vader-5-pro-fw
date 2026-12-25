#ifndef SI_FRAME_H
#define SI_FRAME_H

#include "base/wire.h"

typedef enum { FRAME_OK, FRAME_UNAVAILABLE = 4 } FrameResult;

void frame_init(Frame *frame, Command command);
uint8_t frame_checksum(const uint8_t *body);
void frame_stage(const void *frame, unsigned length);
FrameResult frame_send(Frame *frame);
void frame_ack(Command command, uint8_t value);

#endif
