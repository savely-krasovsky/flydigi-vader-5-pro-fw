#include "cpu/br23/setup.h"
#include "driver/br23.h"

void reset_source_dump(void)
{
    (void)JL_RST->SRC;
}
