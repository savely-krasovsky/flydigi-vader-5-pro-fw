"""Run Main's wireless output transitions against the booted SI tasks."""

import sys
from pathlib import Path
from struct import pack

from arm_link import BLUETOOTH, FLASHPLAY, IDENTIFY, SWITCH, MainLink, images
from board import CONTROLLER, TX, packet
from diff_dongle import check_hci
from diff_le import RADIOS, SLOTS
from machine import require


# Main has a saved pairing flag or an empty slot. SI always starts with
# an erased record store, so the two ends need not agree on first boot.
def run(main, source, mode, paired):
    link = MainLink(main, source)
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
    for tick in range(104):
        ms = link.elapse()
        # An uninitialized Main waits 900 ms, then probes SI again.
        pressed = tick & 1
        link.controls.sample(pressed << 4, (0, 0), None)  # Main A
        start = len(requests)
        response = link.poll()
        if not paired and ms <= 900:
            require(not response[8] and requests[start:] == ([IDENTIFY] if ms == 900 else []),
                    f"Wireless pairing quiet period at {ms} ms")
        else:
            key = 5 if mode == SWITCH else 4
            sample = pack("<5BI", 77, 128, 127, 128, 127, pressed << key) + bytes(15)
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
