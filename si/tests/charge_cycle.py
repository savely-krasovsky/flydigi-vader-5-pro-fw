"""RTC comparator wakes on the booted board, with the real event and input tasks."""

from copy import deepcopy

from adc_cycle import BatteryScan, TOTAL
from addresses import at, field
from board import PORTS, controller, packet
from boot_contract import interrupt
from charger_start import BOARD_CHARGER, ONLINE
from charging import DETECT, FULL_TIMER, INPUT_TIMER, LDO5V, LVCMP, SOURCE
from context import RATE
from kernel import RUNNING
from machine import require
from test_diff_dongle import compare_state
from timers import HIGH_TICKS, LINE as TIMER1_IRQ
from usb import CONTROL
from wakeup import IRQ, RTC

SUBSOURCE = 0xA9
PA8 = 1 << 8
CHARGER, OTG = 0x43484700, 0x4F544700
START, CLOSE, FULL, KEEP, INPUT, OFF = range(6)
CONNECT, DISCONNECT = 2, 3


def wake(cpu, above_battery, supply, *, full):
    # The subsource bits indicate which comparator changed. Leave the
    # full indication asserted while its timer samples the source.
    regs = cpu.p33.regs
    regs[SUBSOURCE] = 0
    for index, (reg, active) in enumerate(((LVCMP, above_battery), (LDO5V, supply))):
        if bool(regs[reg] & DETECT) != active:
            regs[SUBSOURCE] |= 1 << index
            regs[reg] ^= DETECT
    regs[SOURCE] = 64 if full else 8
    if full:
        cpu.regs[PORTS[0]] |= PA8
    else:
        cpu.regs[PORTS[0]] &= ~PA8
    cpu.regs[RTC] |= 1
    interrupt(cpu, IRQ)
    cpu.regs[RTC] &= ~1
    timer, = cpu.read(FULL_TIMER if full else INPUT_TIMER, "I")
    require(timer, "RTC wake started a timer")


def watch_charge(cpu):
    start, = cpu.read(HIGH_TICKS, "I")
    notifications, delivered = [], []

    def notify(code, *_):
        notifications.append((cpu.read(HIGH_TICKS, "I")[0]-start, code))

    def dispatch(event, *_):
        kind, source, code = cpu.read(event, "B3xIB")
        if kind == 4 and source in (CHARGER, OTG):
            task, = cpu.read(RUNNING, "I")
            require(cpu.load(task+field("Task.name"), 9) == b"app_core\0", "Device event task")
            delivered.append((cpu.read(HIGH_TICKS, "I")[0]-start, source, code))

    cpu.observe_call("charger_notify", notify)
    cpu.observe_call("app_core_event_handler", dispatch)
    return notifications, delivered


def power_pointers(rebuilt, pointers):
    pointers = deepcopy(pointers)
    if pointers.fields:
        pointers.bind(controller("usb_parts"), at("hid_configure"),
                      rebuilt.symbols["hid_configure"])
    return pointers


def charge_frame(original, rebuilt, pointers, sample, *, scan=None):
    pair = original, rebuilt
    if scan:
        previous, = original.read(TOTAL, "I")
    # Five 2 ms timer interrupts before each 10 ms input tick.
    for _ in range(5):
        if scan:
            scan.interval(pair)
        for cpu in pair:
            interrupt(cpu, TIMER1_IRQ)
        compare_state(*pair, pointers)
    reply = original.transaction(sample)
    require(reply == rebuilt.transaction(sample), "Input power over SPI")
    outputs = original.next_frame()
    require(outputs == rebuilt.next_frame() and [k for k, _ in outputs] == ["led"],
            "Input and LEDs while charging")
    compare_state(*pair, pointers)
    require(original.usb == rebuilt.usb and original.transfers == rebuilt.transfers,
            "USB bank and transaction order")
    if scan:
        scan.check_frame(pair, previous)
    return reply


def compare_charge(original, rebuilt, pointers):
    pair = original, rebuilt
    saved = original.contents()
    pointers = power_pointers(rebuilt, pointers)
    events = [watch_charge(cpu) for cpu in pair]
    for cpu in pair:
        config, = cpu.read(controller("charger"), "I")
        require(config == cpu.at(BOARD_CHARGER), "Charger uses the board settings")
        require(cpu.read(config, "6BH") == (1, 0, 8, 4, 0, 0, 100), "Charger platform data")
    sample = packet(0x24, bytes((78, 127, 127, 127, 127)) + bytes(19))

    adc = BatteryScan()

    def run(frames, *, above_battery, supply, status, full=False, scan_frame=None):
        for cpu in pair:
            wake(cpu, above_battery, supply, full=full)
        compare_state(*pair, pointers)
        link = []
        for frame in range(frames):
            scan = adc if frame == scan_frame else None
            link.append(charge_frame(*pair, pointers, sample, scan=scan)[10])
        require(original.read(INPUT_TIMER, "2I") == (0, 0), "Charger timers stopped")
        require(original.read(controller("charge_status"), "I") == (status,),
                "Application charge status")
        require(original.read(ONLINE, "B") == (supply,), "Charger online flag")
        return link

    # Drive ADC interrupts on the last low-speed frame and the first high-speed frame.
    require(run(11, above_battery=True, supply=True, status=1, scan_frame=10) == [0]*10 + [1],
            "USB attached")
    require(original.read(controller("usb_parts"), "I") == (original.at("hid_configure"),) and
            original.read(controller("usb"), "I") != (0,), "HID setup and USB work area")
    require(original.regs[CONTROL] == 0x83D and len(original.transfers) == 19, "USB on")
    require(run(10, above_battery=True, supply=True, status=4, full=True, scan_frame=0) == [1]*10,
            "Full charge")
    require(adc.count == 150, "Battery samples across USB attachment")
    require(original.read(controller("charge_samples"), "2B") == (10, 2), "Ten PA8 samples")
    require(run(11, above_battery=False, supply=True, status=3) == [1]*10 + [0],
            "Below the battery threshold")
    require(original.regs[CONTROL] == 0x3C, "USB disconnect in progress")
    require(run(23, above_battery=False, supply=False, status=6) == [0]*23, "USB detached")
    require(original.regs[CONTROL] == 0 and len(original.transfers) == 27 and
            original.read(controller("usb"), "I") == (0,), "USB released")

    require(original.read(RATE, "3I") == (192000000, 64000000, 24000000), "Clock after detach")
    require(events[0] == events[1], "Charger and OTG event order")
    notified, delivered = events[0]
    require(notified == [(51, INPUT), (51, START), (81, FULL), (156, KEEP),
                         (271, CLOSE), (271, OFF)], "Timer 1 sample thresholds")
    require(delivered == [(55, CHARGER, INPUT), (55, CHARGER, START), (55, OTG, CONNECT),
                          (85, CHARGER, FULL), (160, CHARGER, KEEP), (235, OTG, DISCONNECT),
                          (275, CHARGER, CLOSE), (275, CHARGER, OFF)], "Application events")
    require(original.contents() == rebuilt.contents() == saved, "Charger changed NOR")
    print("Four RTC wakes, 275 Timer 1 ticks, 150 ADC readings, 55 SPI frames and USB on/off match")
