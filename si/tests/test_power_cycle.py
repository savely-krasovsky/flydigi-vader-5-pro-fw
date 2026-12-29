"""Timing and the two distinct sleep callbacks on the board."""

from addresses import at
from board import controller
from context import JIFFIES, TIMER
from flash import SFC
from kernel import LOCK_DEPTH, TICKS
from power_cycle import PowerCycle
from sleep import USB_IDLE


def test_board_power(elf):
    si = PowerCycle(elf=elf)
    config = si.call_stack
    si.store(config, si.load(si.symbols["board_power"], si.image.size("PowerConfig")))
    # The driver must use the levels and delay of the supplied board.
    for name, value in (("delay_scale", 96), ("vddiom", 4), ("vddiow", 1), ("weak_level", 6)):
        si.write(config + si.image.field(f"PowerConfig.{name}"), "B", value)
    si.p33.regs[5] = 0xFF
    si.write(at("power", "flags"), "B", 4)
    delays = []
    for name in ("flash_route", "sleep_timer_start"):
        si.observe_call(name, lambda *_: delays.append(si.read(at("power", "delay_scale"), "B")[0]))
    si.call("power_start", config, budget=30000)
    assert delays == [0, 96]
    assert si.read(at("power", "flags"), "B") == (0,)
    assert si.read(at("power", "weak_level"), "B") == (6,)
    assert si.p33.regs[5] == 0xDC


def test_duration(elf):
    # 30 ticks become 9830 cycles at 32768 Hz. The conversion back
    # loses 13 us. An early wake uses the running counter instead.
    for active, duration, ticks in ((0, 299987, 29), (4, 100006, 10)):
        si = PowerCycle(elf=elf)
        si.prepare_sleep()
        si.p33.regs[0x35] = active
        si.call("power_sleep", budget=50000)
        assert si.read(at("power", "duration"), "I") == (duration,)
        assert si.read(TICKS, "I") == (ticks,)
        assert si.read(JIFFIES, "I") == (10 + ticks,)
        assert si.read(LOCK_DEPTH, "I") == (0,)
        assert si.regs[TIMER] == 65
        assert si.p33.regs[9] == 0xA5
        assert si.usb[0] == 41
        assert si.regs[0x1E5000] & 64 == 64
        assert [v for addr, v in si.writes if addr == SFC] == [0, 1]


def test_veto(elf):
    for usb, active, minimum in ((0, 0, 129), (1, 2, 7168), (1, 0, 9831)):
        si = PowerCycle(elf=elf)
        si.prepare_sleep()
        si.write(USB_IDLE, "I", usb)
        si.write(at("power", "minimum"), "I", minimum)
        si.p33.regs[0x35] = active
        si.call("power_sleep", budget=10000)
        assert si.read(at("power", "duration"), "I") == (0,)
        assert si.read(LOCK_DEPTH, "I") == (0,)
        assert SFC not in dict(si.writes)


def test_off(elf):
    si = PowerCycle(elf=elf)
    si.p33.regs.update({addr: 255 for addr in range(0x8099, 0x809E)})
    si.regs[0x1E5050] = 0xFFFF
    si.call("board_power_off")
    assert si.regs[0x1E5050] == 4
    assert si.regs[0x1E5008] == 0xFCFF
    assert si.regs[0x1E500C] == 0x300
    assert si.p33.regs[0x8099] == 0xFE
    assert si.p33.regs[0x809A] == 0xFE
    assert si.p33.regs[0x809B] == 0xFD
    assert si.p33.regs[0x809C] == 0xFC
    assert si.p33.regs[0x809D] == 0xFC


def test_settings(elf):
    si = PowerCycle(elf=elf)
    si.p33.regs.update({0x94: 7, 0xC0: 58})
    record = bytes([0x55, 7, 8, 224, 0, 198]) + bytes(18)
    si.board_setup(record)
    assert si.read(at("runtime"), "B") == (8,)
    assert si.read(controller("startup_option"), "B6xB11xB") == (4, 184, 198)
    assert si.read(at("active_wake"), "I") == (si.symbols["wake_profiles"],)
    assert si.p33.regs[0x94] == 3
