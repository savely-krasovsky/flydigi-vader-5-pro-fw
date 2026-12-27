#include "system/stack_pages.h"
#include <string.h>

/* PI32v2 exception return consumes these three words before restoring
 * the general registers. The register pattern identifies an unused
 * register in a post-mortem stack trace. */
typedef struct {
    void (*entry)(void);
    uint32_t return_address, status;
    uint32_t general[16];
} Context;

_Static_assert(sizeof(Context) == 76 && offsetof(Context, general) == 12, "PI32v2 context");

uint32_t *stack_prepare(uint32_t *top, void (*entry)(void))
{
    Context *frame = (Context *)((uintptr_t)top + sizeof *top - sizeof(Context));
    frame->general[0] = 0;
    frame->status = 0;
    frame->entry = entry;
    frame->return_address = 0x5555aaa3;
    frame->general[1] = 0x01010101;
    frame->general[2] = 0x02020202;
    frame->general[3] = 0x03030303;
    frame->general[4] = 0x04040404;
    frame->general[5] = 0x05050505;
    frame->general[6] = 0x06060606;
    frame->general[7] = 0x07070707;
    frame->general[8] = 0x08080808;
    frame->general[9] = 0x09090909;
    frame->general[10] = 0x10101010;
    frame->general[11] = 0x11111111;
    frame->general[12] = 0x12121212;
    frame->general[13] = 0x13131313;
    frame->general[14] = 0x14141414;
    frame->general[15] = 0x15151515;
    return (uint32_t *)frame;
}

void stack_activate(Task *task)
{
    uintptr_t begin = spare_begin(stack_base(task));
    mmu_map(begin, spare_size(task, begin));
    memset((void *)begin, GUARD_BYTE, sizeof(uint32_t));
}
