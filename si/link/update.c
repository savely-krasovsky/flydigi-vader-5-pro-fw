#include "include_lib/btctrler/controller_update.h"

/* Both update requests reach the same empty board callback in 3.6.0.5. */
void mode_update(UpdateMode mode)
{
    (void)mode;
}
