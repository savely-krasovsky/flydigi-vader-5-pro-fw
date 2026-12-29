"""Exercise ordinary C code and state in a separately linked test image."""

from struct import pack

import pytest

from addresses import field, size
from boot_contract import check_geometry
from image_boot import load_flat
from kernel import DEADLINE, SCHEDULER, seed_scheduler
from machine import DATA, DATA_SIZE, FLASH, require
from nor_boot import VolumeBoot
from sleep import USB_IDLE
from timers import LINE as TIMER1_IRQ


def check_limits(symbols):
    ram_size = symbols["__ram_size"]
    # Removing code can move the RAM copy before its original load address.
    load = DATA + DATA_SIZE - ram_size - 4
    trial = dict(symbols, __ram_load=load, __flash_end=load, __external_load=load + ram_size)
    check_geometry(trial, load + ram_size - FLASH)
    # Check the last legal word and the next one for each flash layout.
    for development, growth in ((0, 0), (1, 2164)):
        load = DATA + DATA_SIZE - ram_size + growth
        trial = dict(symbols, __relocate_cfg=development, __ram_load=load,
                     __flash_end=load, __external_load=load + ram_size,
                     __flash_limit=load + ram_size)
        check_geometry(trial, load + ram_size - FLASH)
        for key in ("__ram_load", "__flash_end", "__external_load"):
            trial[key] += 4
        with pytest.raises(AssertionError, match="BR23 RAM load"):
            check_geometry(trial, load + ram_size - FLASH + 4)
        # A linker limit one word too high would accept the same overflow.
        trial["__flash_limit"] += 4
        with pytest.raises(AssertionError, match="Flash limit"):
            check_geometry(trial, load + ram_size - FLASH + 4)


def test_development_image(elf, binary):
    image, symbols = load_flat(elf, binary)
    require(symbols["__relocate_cfg"] == 1, "Development profile")
    check_limits(symbols)
    link = symbols["sample_app"] + field("Application.link")
    timer = symbols["static_hi_timer_begin"]
    require(symbols["static_hi_timer_end"] == timer + size("StaticTimer") ==
            symbols["applications"], "One high timer before the application registry")
    saved = None
    # NOR programming delays one Timer 1 interrupt. Restart needs no writes.
    for ticks, deadline in ((1, 14), (0, 0)):
        cpu = VolumeBoot(app=image, names=elf)
        saved = cpu.launch_volume(saved)
        require(cpu.read(symbols["sample_ticks"], "I") == (ticks,), "Timer 1 callback count")
        require(cpu.read(timer, "4I") ==
                (symbols["sample_tick"], symbols["sample_ticks"], 6, deadline),
                "Static timer callback, argument, interval and deadline")
        require(cpu.read(symbols["sample_starts"], "I") == (1,), "Sample client started once")
        require(cpu.read(symbols["sample_levels"], "I") == (symbols["sample_table"],),
                "Sample device configuration")
        require(cpu.read(link, "3I") == (link, link, 0), "Sample list and context at startup")
        require(cpu.call("sample_report", 0) == 0, "Inactive sample application")
        available, = cpu.read(symbols["heap_available"], "I")
        require(cpu.call("sample_select", 1) == 0, "Start sample application")
        require(cpu.read(symbols["heap_available"], "I")[0] < available, "History allocated")
        require(cpu.read(symbols["active_apps"], "I") == (link,), "Sample application selected")

    # The first active tick runs the callback. Its period is three 2 ms ticks.
    for count in (1, 1, 1, 2):
        cpu.interrupt(TIMER1_IRQ)
        require(cpu.read(symbols["sample_ticks"], "I") == (count,), "Static timer period")

    # Give the idle task a 30 ms window. Nonzero history must veto sleep.
    seed_scheduler(cpu, (0,))
    cpu.write(SCHEDULER, "I", 2)
    cpu.write(DEADLINE, "I", 3)
    cpu.write(USB_IDLE, "B", 1)
    require(cpu.call("sleep_timeout", 0) == 30000, "Empty sample history allows sleep")

    # The serial number starts at one, the history at zero. Cross the
    # ring boundary and exercise both ends of the lookup table.
    require(cpu.call("sample_mean", 16) == 0, "Uninitialized history")
    require(cpu.call("sample_report", 1024) == 0, "Invalid index")
    history = []
    inputs = (0, 1, 511, 1023) * 4 + (1023, 511, 0, 1)
    for serial, index in enumerate(inputs, 1):
        history.append({0: 7, 511: 91, 1023: 4095}.get(index, 0))
        expected = serial << 16 | sum(history[-16:])
        report = cpu.call("sample_report", index)
        mean = cpu.call("sample_mean", 3)
        require(report == expected, "Sequence and running sum")
        require(mean == sum(history[-3:]) // 3, "History after report")
        packet = cpu.call("sample_notification", 0x1234, report, mean)
        require(cpu.load(packet, 9) == pack("<BHIH", 0x1B, 0x1234, report, mean), "ATT report")
    require(cpu.call("sleep_timeout", 0) == 0, "Active sample history prevents sleep")
    require(cpu.call("sample_select", 0) == 0, "Leave sample application")
    require(cpu.call("sample_select", 0) == 0, "Leave inactive sample application")
    require(cpu.read(symbols["heap_available"], "I") == (available,), "History freed")
    require(cpu.read(link, "3I") == (link, link, 0), "Sample list and context after exit")
    require(cpu.read(symbols["active_apps"], "I") ==
            (symbols["dongle_app"] + field("Application.link"),) and
            cpu.call("sample_report", 0) == 0, "Return to dongle")
    require(cpu.call("sleep_timeout", 0) == 30000, "Released history allows sleep")
    require(cpu.call("sample_select", 1) == 0 and cpu.call("sample_report", 0) == (1 << 16 | 7),
            "Restart clears sample history and restores the sequence")
    require(cpu.call("sample_select", 0) == 0 and
            cpu.read(symbols["heap_available"], "I") == (available,),
            "Restarted sample releases its history")
