#include <jieli_types.h>
#include <system/syscfg_id.h>

/* A kit update must not redirect reads or writes on an existing board. */
_Static_assert(CFG_USER_DEFINE_BEGIN == 1 && CFG_USER_DEFINE_END == 49 &&
                   CFG_STORE_VM_ONLY_BEGIN == 50 && CFG_STORE_VM_ONLY_END == 99 &&
                   CFG_STORE_BIN_ONLY_BEGIN == 512 && CFG_STORE_BIN_ONLY_END == 700,
               "SI configuration storage ranges");
_Static_assert(CFG_BT_NAME == 101 && CFG_BT_MAC_ADDR == 102 && CFG_BT_FRE_OFFSET == 110 &&
                   CFG_BT_RF_POWER_ID == 601 && CFG_TWS_PAIR_CODE_ID == 602 && CFG_AEC_ID == 604 &&
                   CFG_LRC_ID == 607,
               "SI configuration IDs");
