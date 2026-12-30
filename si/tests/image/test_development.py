"""Exercise ordinary C code and state in a separately linked test image."""

from struct import pack

import pytest

from addresses import at, size
from boot_contract import check_geometry
from image_boot import load_flat
from kernel import DEADLINE, MASK, RUNNING, TICKS
from machine import DATA, DATA_SIZE, FLASH, require
from nor_boot import VolumeBoot
from sleep import USB_IDLE
from timers import LINE as TIMER1_IRQ


def check_limits(symbols):
    ram_size = symbols["__ram_size"]
    # Removing code can move the RAM copy before its original load address.
    load = DATA + DATA_SIZE - ram_size - 4
    trial = dict(symbols, __ram_load=load, __flash_end=load, __external_load=load + ram_size)
    check_geometry(trial, load + ram_size - FLASH, development=True)
    # A development ELF cannot authorize a larger slot for a normal boot,
    # even when this particular image fits before the original cfg_tool.bin.
    with pytest.raises(AssertionError, match="relocation mode"):
        check_geometry(trial, load + ram_size - FLASH)
    # Check the last legal word and the next one for each flash layout.
    for development, growth in ((0, 0), (1, 2164)):
        load = DATA + DATA_SIZE - ram_size + growth
        trial = dict(symbols, __relocate_cfg=development, __ram_load=load,
                     __flash_end=load, __external_load=load + ram_size,
                     __flash_limit=load + ram_size)
        check_geometry(trial, load + ram_size - FLASH, development=development)
        for key in ("__ram_load", "__flash_end", "__external_load"):
            trial[key] += 4
        with pytest.raises(AssertionError, match="BR23 RAM load"):
            check_geometry(trial, load + ram_size - FLASH + 4, development=development)
        # A linker limit one word too high would accept the same overflow.
        trial["__flash_limit"] += 4
        with pytest.raises(AssertionError, match="Flash limit"):
            check_geometry(trial, load + ram_size - FLASH + 4, development=development)


def sleep_window(cpu):
    # Give idle three ticks, keeping the tasks and their queues intact for
    # subsequent requests from user_main.
    idle, = cpu.read(cpu.symbols["xIdleTaskHandle"], "I")
    now, = cpu.read(TICKS, "I")
    window = {RUNNING: idle, MASK: 1, DEADLINE: now + 3}
    saved = {address: cpu.read(address, "I")[0] for address in window}
    for address, value in window.items():
        cpu.write(address, "I", value)
    result = cpu.call("sleep_timeout", 0)
    for address, value in saved.items():
        cpu.write(address, "I", value)
    return result


def select_sample(cpu, enable):
    owner, = cpu.read(RUNNING, "I")
    result = cpu.call("sample_select", enable, budget=200000)
    require(cpu.read(RUNNING, "I") == (owner,), "Application switch returned to its caller")
    return result


def test_development_image(elf, binary):
    image, symbols = load_flat(elf, binary, development=True)
    check_limits(symbols)
    link = at("sample_app", "entry")
    timer = symbols["static_hi_timer_begin"]
    require(symbols["static_hi_timer_end"] == timer + size("static_sys_timer") ==
            symbols["app_begin"], "One high timer before the application registry")
    saved = None
    # NOR programming delays one Timer 1 interrupt. Restart needs no writes.
    for ticks, deadline in ((1, 14), (0, 0)):
        cpu = VolumeBoot(app=image, names=elf)
        saved = cpu.launch_volume(saved)
        # Keep user_main's live stack while start_app waits for app_core.
        cpu.call_stack = cpu.cpu.get_reg("sp") - size("intent")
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
        # An intent without a name or action class selects no application.
        cpu.store(cpu.call_stack, bytes(size("intent")))
        result = cpu.call("start_app", cpu.call_stack, budget=200000)
        require(result == (-22 & 0xFFFFFFFF), "Missing application status from app_core")
        require(select_sample(cpu, 1) == 0, "Start sample application")
        require(cpu.read(symbols["heap_available"], "I")[0] < available, "History allocated")
        require(cpu.read(symbols["head"], "I") == (link,), "Sample application selected")

    # The first active tick runs the callback. Its period is three 2 ms ticks.
    for count in (1, 1, 1, 2):
        cpu.interrupt(TIMER1_IRQ)
        require(cpu.read(symbols["sample_ticks"], "I") == (count,), "Static timer period")

    cpu.write(USB_IDLE, "B", 1)
    require(sleep_window(cpu) == 30000, "Empty sample history allows sleep")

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
    require(sleep_window(cpu) == 0, "Active sample history prevents sleep")
    require(select_sample(cpu, 0) == 0, "Leave sample application")
    require(select_sample(cpu, 0) == 0, "Leave inactive sample application")
    require(cpu.read(symbols["heap_available"], "I") == (available,), "History freed")
    require(cpu.read(link, "3I") == (link, link, 0), "Sample list and context after exit")
    require(cpu.read(symbols["head"], "I") ==
            (at("dongle_app", "entry"),) and
            cpu.call("sample_report", 0) == 0, "Return to dongle")
    require(sleep_window(cpu) == 30000, "Released history allows sleep")
    require(select_sample(cpu, 1) == 0 and cpu.call("sample_report", 0) == (1 << 16 | 7),
            "Restart clears sample history and restores the sequence")
    require(select_sample(cpu, 0) == 0 and
            cpu.read(symbols["heap_available"], "I") == (available,),
            "Restarted sample releases its history")
