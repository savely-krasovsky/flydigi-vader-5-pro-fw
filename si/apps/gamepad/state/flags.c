#include "apps/gamepad/state/flags.h"
#include "base/state.h"

MODULE_STATE struct {
    volatile uint32_t link, report;
} flag_words;

uint32_t link_flags(void)
{
    return flag_words.link;
}

bool link_flags_test(uint32_t mask)
{
    return flag_words.link & mask;
}

void link_flags_set(uint32_t mask)
{
    flag_words.link |= mask;
}

void link_flags_clear(uint32_t mask)
{
    flag_words.link &= ~mask;
}

void link_flags_write(uint32_t flags)
{
    flag_words.link = flags;
}

uint32_t report_flags(void)
{
    return flag_words.report;
}

bool report_flags_test(uint32_t mask)
{
    return flag_words.report & mask;
}

void report_flags_set(uint32_t mask)
{
    flag_words.report |= mask;
}

void report_flags_clear(uint32_t mask)
{
    flag_words.report &= ~mask;
}

void report_flags_write(uint32_t flags)
{
    flag_words.report = flags;
}
