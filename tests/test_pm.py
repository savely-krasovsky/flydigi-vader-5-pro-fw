"""Check B80 wakeup code and state in the linked firmware."""

from struct import pack, unpack_from

from unicorn.arm_const import (
    UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP,
)

from match import ELF, TARGET, read_object, sections
from tc32 import END, IO, RAM, RAM_SIZE, Routine, firmware, initial_ram, symbols, u


def verify_pm():
    elf = ELF.read_bytes()
    rows = sections(elf)
    objects = {name: (addr, size, sec) for name, addr, size, sec in read_object(elf)[1] if size}
    for name in ("pm_wait_bbpll_done", "crystal_manual_settle", "start_reboot",
                 "pm_wait_xtal_ready", "sleep_start", "pm_get_32k_tick", "cpu_set_32k_tick",
                 "cpu_wakeup_init", "cpu_sleep_wakeup_32k_rc", "pm_tim_recover_32k_rc", "irq_handler"):
        assert rows[objects[name][2]][0] == ".ram_code", name

    for name, width, value in (
        ("g_pm_suspend_delay_us", "I", 200),
        ("g_pm_xtal_stable_suspend_nopnum", "I", 250),
        ("g_pm_xtal_stable_loopnum", "I", 10),
        ("g_pm_suspend_power_cfg", "B", 0x83),
        ("tl_24mrc_cal", "B", 0x80),
    ):
        addr, _, sec = objects[name]
        section, base, data, _ = rows[sec]
        assert section == ".retention_data", name
        assert unpack_from("<" + width, data, addr - base) == (value,), name
    assert ("cpu_set_gpio_wakeup" in symbols) == (TARGET == "controller")
    print(f"{TARGET} wakeup code in RAM and retention defaults verified")


class ColdBoot(Routine):
    """Run main and the SDK wakeup path up to calibration or reboot."""

    def __init__(self):
        super().__init__(firmware(), symbols["main"])
        self.c.mem_map(IO, 0x2000, u.UC_PROT_READ | u.UC_PROT_WRITE)
        self.hooks = {symbols[name]: name for name in (
            "analog_read", "analog_write", "pm_wait_xtal_ready", "pm_wait_bbpll_done",
            "rc_32k_cal", "otp_set_active_mode", "otp_read", "otp_set_deep_standby_mode",
            "user_read_flash_value_calib", "start_reboot",
        )}

    def code(self, c, pc, n, arg):
        if pc == symbols["cpu_wakeup_init"]:
            assert c.reg_read(UC_ARM_REG_R0) == 0  # Internal capacitors
        name = self.hooks.get(pc)
        if name is None:
            return super().code(c, pc, n, arg)
        if name in ("user_read_flash_value_calib", "start_reboot"):
            self.events.append(name)
            c.emu_stop()
            return
        if name == "analog_read":
            c.reg_write(UC_ARM_REG_R0, 0)  # Power-on, no retained state
        if name.startswith("otp_"):
            self.events.append(name)
        if name == "otp_read":
            assert c.reg_read(UC_ARM_REG_R0) == 0x3fb4 and c.reg_read(UC_ARM_REG_R1) == 1
            c.mem_write(c.reg_read(UC_ARM_REG_R2), pack("<I", self.word))
        c.reg_write(UC_ARM_REG_PC, c.reg_read(UC_ARM_REG_LR))

    def check(self, word, outcome):
        self.word, self.events = word, []
        self.visited, self.stores = set(), []
        self.c.mem_write(RAM, bytes(initial_ram()))
        self.c.mem_write(IO, bytes(0x2000))
        self.c.reg_write(UC_ARM_REG_SP, RAM + RAM_SIZE)
        self.c.emu_start(self.start | 1, END, count=5000)
        assert symbols["cpu_wakeup_init"] in self.visited
        assert self.events == [
            "otp_set_active_mode", "otp_read", "otp_set_deep_standby_mode", outcome
        ], self.events


if __name__ == "__main__":
    verify_pm()
    boot = ColdBoot()
    boot.check(0x10000000, "user_read_flash_value_calib")
    boot.check(0xffffffff, "user_read_flash_value_calib")
    boot.check(0x10000001, "start_reboot")
    print(f"{TARGET} cold boot checked with programmed, erased and unexpected OTP words")
