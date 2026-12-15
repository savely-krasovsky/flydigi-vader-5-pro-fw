#ifndef F5_BOOT_H
#define F5_BOOT_H
#include "driver.h"
#include "platform.h"
#include "calibration.h"

#if PACKAGE_TYPE != FLASH_PACKAGE
#error "Select FLASH_PACKAGE in the B80 SDK calibration.h for the Vader 5 Pro"
#endif

extern unsigned char otp_program_flag;

/* The F5 wakeup routine accepts a specific word or erased OTP.
 * Read it before enabling RF, as required on early B80 revisions. */
static inline void check_board_otp(void)
{
    unsigned int word = ~0u;
    if (!otp_program_flag)
        otp_set_active_mode();
    otp_read(0x3fb4, 1, &word);
    if (!otp_program_flag)
        otp_set_deep_standby_mode();
    if (word != 0x10000000 && word != ~0u)
        start_reboot();
}

static inline void init_platform(void)
{
    blc_pm_select_internal_32k_crystal();
    cpu_wakeup_init(INTERNAL_CAP_XTAL24M);
    check_board_otp();
    wd_32k_stop();
    user_read_flash_value_calib();
    clock_init(SYS_CLK_48M_Crystal);
    gpio_init(1);
}

#endif
