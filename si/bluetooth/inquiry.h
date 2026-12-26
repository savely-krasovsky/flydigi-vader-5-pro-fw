#ifndef SI_INQUIRY_H
#define SI_INQUIRY_H

#include "bluetooth/discovery.h"

typedef struct {
    FhsInfo remote;
    uint8_t *eir;
    uint16_t length;
} InquiryResult;

enum { INQUIRY_HISTORY = 30 };

struct Inquiry {
    uint8_t agc, state, substate, train;
    uint8_t fhs[20], eir[240];
    union {
        uint16_t result_crc[INQUIRY_HISTORY + 1];
        struct {
            uint16_t history[INQUIRY_HISTORY];
            uint8_t received, limit;
        };
    };
    uint16_t clock_offset;
    uint32_t train_clock, timeout;
    RadioActivity activity;
    RadioFrame *frame;
    ListHead results;
    InquiryResult result;
    int (*complete)(InquiryResult *);
};

_Static_assert(sizeof(InquiryResult) == 36 && offsetof(InquiryResult, eir) == 28, "Inquiry result");
_Static_assert(sizeof(struct Inquiry) == 416 && offsetof(struct Inquiry, result_crc) == 264 &&
                   offsetof(struct Inquiry, received) == 324 &&
                   offsetof(struct Inquiry, train_clock) == 328 &&
                   offsetof(struct Inquiry, timeout) == 332 &&
                   offsetof(struct Inquiry, activity) == 336 &&
                   offsetof(struct Inquiry, frame) == 364 &&
                   offsetof(struct Inquiry, result) == 376 &&
                   offsetof(struct Inquiry, complete) == 412,
               "Classic inquiry");

void radio_start_inquiry(const uint8_t *lap, int milliseconds, uint8_t limit);
void radio_stop_inquiry(void);
void inquiry_cancel(void);
void inquiry_received(RadioFrame *frame, unsigned status, unsigned header);
void inquiry_timeout(void);
int inquiry_complete(InquiryResult *result);

#endif
