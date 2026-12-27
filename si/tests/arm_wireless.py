"""Run Main's wireless output transitions against the booted SI tasks."""

import sys
from pathlib import Path
from struct import pack

from arm_link import BLUETOOTH, FLASHPLAY, IDENTIFY, SWITCH, MainLink, images
from board import CONTROLLER, TX, packet
from diff_dongle import check_hci
from diff_le import RADIOS, SLOTS
from machine import require

from elf import field, sym
from test_command import BUFFER

HOME = 1 << 27
MENU = 1 << 24


def default_global(arm):
    """Load Main's defaults, including the option to forward Home."""
    address = arm.call(sym("default_global"), BUFFER)
    size = int.from_bytes(arm.cpu.mem_read(BUFFER, 2), "little")
    record = arm.cpu.mem_read(address, size)
    arm.cpu.mem_write(arm.call(sym("settings")) + field("Settings.global"), bytes(record))


def check_home(si, mode, pressed, home, menu, ticks):
    # Main swaps A and B only in Switch mode. Home and Menu have their own
    # SI indices and appear in both Switch layouts, outside the Xbox bitmap.
    face = pressed << (1 if mode == SWITCH else 2)
    buttons = face | (home << 16) | (menu << 17)
    require(si.read(CONTROLLER+288, "I") == (buttons,), "SI wireless buttons")
    require(si.read(CONTROLLER+136, "H") == (ticks,), "SI Home hold duration")
    # Past the 32-tick warmup the Main sample supplies both bytes of
    # each axis. The simple Switch and Xbox reports both invert Y.
    axes = (0x8080, 0x7F7F) * 2
    if mode == SWITCH:
        extra = (home << 4) | (menu << 5)
        standard = bytes((pressed << 2, 0x80 | extra, 0)) + b"\x08\x88\x80" * 2
        simple = pack("<3B4H", pressed << 1, extra, 8, *axes)
        require(si.load(CONTROLLER+789, 9) == standard, "Switch standard Home and Menu")
        require(si.load(CONTROLLER+1565, 11) == simple, "Switch simple Home and Menu")
    else:
        report = pack("<B6HBH", 1, *axes, 0, 0, 0, pressed)
        require(si.load(CONTROLLER+1628, 16) == report, "Xbox report during Home")


# Main has a saved pairing flag or an empty slot. SI always starts with
# an erased record store, so the two ends need not agree on first boot.
def run(main, source, mode, paired):
    link = MainLink(main, source)
    if paired and mode != FLASHPLAY:
        default_global(link.arm)
    reset = link.start(mode, paired)
    require(reset == (not paired and mode != FLASHPLAY), "Wireless pairing reset")
    events = []
    if reset:
        events.extend(link.restart(mode, cable=False))
        check_hci(events, mode.si_mode, 1)
    si = link.si
    saved = si.contents()
    serial = IDENTIFY[7:20]
    requests = si.requests
    held = 0
    for tick in range(104):
        ms = link.elapse()
        # An uninitialized Main waits 900 ms, then probes SI again.
        pressed = tick & 1
        # Wait out the 900 ms quiet period. Hold Home for ten samples,
        # release, then press Home and Menu together.
        menu = mode != FLASHPLAY and ms == 1020
        home = (mode != FLASHPLAY and 910 <= ms <= 1000) or menu
        keys = (HOME if home else 0) | (MENU if menu else 0)
        link.controls.sample((pressed << 4) | keys, (0, 0), None)  # Main A
        start = len(requests)
        response = link.poll()
        if not paired and ms <= 900:
            require(not response[8] and requests[start:] == ([IDENTIFY] if ms == 900 else []),
                    f"Wireless pairing quiet period at {ms} ms")
        else:
            key = 5 if mode == SWITCH else 4
            # With empty settings or Menu held, Bluetooth suppresses Home.
            if mode == BLUETOOTH and (not paired or menu):
                keys &= ~HOME
            buttons = (pressed << key) | keys
            sample = pack("<5BI", 77, 128, 127, 128, 127, buttons) + bytes(15)
            require(requests[-1] == packet(0x24, sample) and len(requests) > start,
                    f"Wireless sample at {ms} ms")
            reply = si.load(TX+4, 10)
            require(reply[6:] == bytes(4), "Idle wireless status and motor levels")
            require(response == reply[1:8] + bytes((1, 1, 0, 0, mode != FLASHPLAY)),
                    "Active Main input and grip source")
        expected = bytes(13) if reset and ms < 900 else serial
        require(si.load(CONTROLLER+682, 13) == expected, "Serial supplied by Main IDENTIFY")
        frame = si.next_frame()
        events.extend(frame)
        require(si.read(CONTROLLER+92, "B") == (mode.si_mode,), "Selected SI mode")
        if tick == 0 and not reset:
            check_hci([event for event in frame if event[0] != "led"], mode.si_mode, 3)
        if mode != FLASHPLAY and ms > 900:
            home = bool(keys & HOME)
            held = held + 1 if home else 0
            check_home(si, mode, pressed, home, menu, held)
        if mode == FLASHPLAY:
            require(si.read(SLOTS, "I") == (RADIOS,), "Flashplay advertising")
    require(si.contents() == saved, "Unexpected NOR update during wireless polling")
    require(len(requests) == (107 if paired else 18) and link.bus.clocks == 64 * len(requests),
            "Wireless SPI traffic")
    require(sum(kind == "led" for kind, _ in events) == 104, "One LED transfer per tick")
    commands = [int.from_bytes(data[:2], "little") for kind, data in events if kind == 1]
    require(sum(kind == 4 for kind, _ in events) == len(commands), "Wireless HCI replies")
    if mode == BLUETOOTH and not paired:
        # The host continues setting up the scan parameters for five ticks
        # after the reset and initial controller configuration.
        require(commands[17:] == [0x80F, 0xC18, 0xC16, 0xC1E, 0xC43, 0xC1C, 0xC47, 0xC5B, 0xC1A],
                "Bluetooth pairing scan setup")
    return dict(requests=requests, replies=link.bus.replies, events=events, nor=saved)


def compare(main, elf, app):
    main = Path(main).read_bytes()
    factory, image = images(elf, app)
    for mode in (BLUETOOTH, SWITCH, FLASHPLAY):
        for paired in (False, True):
            original = run(main, factory, mode, paired)
            rebuilt = run(main, image, mode, paired)
            for kind, expected in original.items():
                require(rebuilt[kind] == expected, f"Wireless {kind} ({mode.mode}, paired={paired})")
            commands = sum(kind == 1 for kind, _ in original["events"])
            print(f"ARM wireless mode {mode.mode}, paired={paired}, {len(original['replies'])} SPI "
                  f"bytes, {commands} HCI commands and 104 LED frames agree")


if __name__ == "__main__":
    compare(*sys.argv[1:])
