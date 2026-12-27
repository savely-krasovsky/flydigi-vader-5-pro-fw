"""Follow the ARM Switch output through USB to the simulated grip timers."""

import sys
from pathlib import Path
from struct import pack

from arm_link import IDENTIFY, SWITCH, MainLink, images, processor
from board import CONTROLLER, TX, packet
from boot_contract import interrupt
from charge_cycle import TIMER1_IRQ, wake
from diff_dongle import check_hci
from diff_endpoint import TX as TX_CSR
from diff_usb_irq import TX_DMA
from machine import require
from usb import COUNT
from usb_start import SILENT, enumerate_switch, stage_output, start_reports, usb_irq

from elf import sym

# A B X Y LB RB - + LS RS U D L R. The columns are the Main controls
# before mapping, the SPI mask and the three Switch USB button bytes.
BUTTONS = ((4, 5, 2), (5, 4, 3), (7, 8, 0), (8, 7, 1), (10, 10, 22), (11, 11, 6),
           (6, 6, 8), (9, 9, 9), (14, 14, 11), (15, 15, 10), (0, 0, 17), (2, 2, 16),
           (3, 3, 19), (1, 1, 18))


def cable_tick(si):
    for _ in range(5):
        interrupt(si, TIMER1_IRQ)


def check_motion(output, frame):
    output(b"\x01\x02" + SILENT*2 + b"\x40\x01")
    require(frame()[13:15] == b"\x80\x40", "Enable Switch motion")
    history = bytes(36)
    # Main exchanges the axes before SPI. SI negates both Y axes and
    # puts acceleration first. This exchange arrives after motion_push,
    # so the trigger bits change one report ahead of the IMU history.
    for scale, (left, right) in enumerate(((127, 128), (128, 127), (255, 255), (0, 0)), 1):
        raw = tuple(scale*x for x in (-257, 514, 771, 1028, -1285, 1542))
        data = frame(triggers=(left, right), motion=raw)
        require(data[3:6] == bytes((128 if right >= 128 else 0, 128, 128 if left >= 128 else 0)),
                "Switch ZR and ZL")
        require(data[13:49] == history, "Switch IMU history before the next sample")
        axes = (-1285, -1028, 1542, 771, -514, 257)
        history = history[12:] + pack("<6h", *(scale*x for x in axes))
    for _ in range(4):
        require(frame()[13:49] == history, "Switch motion after Main stops sampling")
        history = history[12:] + bytes(12)


def run(main, source, paired, early):
    link = MainLink(main, source)
    arm, si = link.arm, link.si
    control, reports, events = [], [], []

    def pulse(**pending):
        usb_irq(si, **pending)
        control.extend(si.control_packets)
        return b"".join(si.control_packets)

    def attach():
        wake(si, True, True, full=False)
        for _ in range(11):
            cable_tick(si)
            events.extend(si.next_frame())
        if early:
            enumerate_switch(si, pulse)

    reset = link.start(SWITCH, paired, cable=attach)
    require(reset == (not early and not paired), "P33 reset on pairing")
    requests = si.requests
    if reset:
        events.extend(link.restart(SWITCH, cable=True))
        si = link.si
        for _ in range(11):
            link.elapse()
            link.poll()
            require(len(requests) == 2, "No SPI clocks during pairing restart")
            cable_tick(si)
            events.extend(si.next_frame())
    if not early:
        enumerate_switch(si, pulse)
    saved = si.contents()

    controls = link.controls

    def output(data):
        stage_output(si, data)
        pulse(tx=0, rx=4)
        require(si.read(CONTROLLER, "B") == (1,), "Switch inbox")

    def frame(mask=0, spi=0, *, triggers=(0, 0), motion=None, motors=bytes(2), report=True):
        cable_tick(si)
        ms = link.elapse()
        controls.sample(mask, triggers, motion)
        start = len(requests)
        result = link.poll()
        if not paired and ms <= 900:
            require(not result[8] and requests[start:] == ([IDENTIFY] if ms == 900 else []),
                    f"Main pairing wait at {ms} ms")
        else:
            left, right = triggers
            buttons = spi | ((left >= 128) << 12) | ((right >= 128) << 13)
            imu = bytes(12)
            if motion is not None:
                gx, gy, gz, ax, ay, az = motion
                imu = pack("<6h", gz, gy, -gx, ay, ax, az)
            sample = pack("<5BIB", 77, 128, 127, 128, 127, buttons, 0) + imu + bytes(triggers)
            require(len(requests) > start and requests[-1] == packet(0x24, sample),
                    "Mapped controls and IMU in Main SPI request")
            reply = si.load(TX+4, 10)
            require(reply[6] == 2 and reply[8:] == motors, "SI USB link and motors")
            require(result == reply[1:8] + b"\x01\x01" + motors + b"\x01", "Main companion input")
        events.extend(si.next_frame())
        require(bool(si.usb[1, TX_CSR] & 1) == report, "EP1 readiness")
        if report:
            require(si.regs[COUNT+4] == 64, "Switch report size")
            reports.append(si.load(TX_DMA, 64))
            si.usb[1, TX_CSR] &= ~1
            return reports[-1]

    start_reports(si, output, frame)
    if not paired:
        while arm.call(sym("ticks")) < 900:
            require(frame()[0] == 0x30, "SI input while Main waits for pairing")
    for bit, spi, hid in BUTTONS:
        data = frame(1 << bit, 1 << spi)
        require(data[0] == 0x30 and data[3:6] == (0x8000 | 1 << hid).to_bytes(3, "little"),
                f"Switch button {bit}")
    check_motion(output, frame)
    controls.grips(bytes(2), (255, 0))
    output(bytes.fromhex("10 00 80 40 41 40") + SILENT)
    frame(report=False)
    frame(motors=b"\xcc\0")
    controls.grips(bytes((141, 0)), (109, 0))
    output(b"\x10\x01" + SILENT + bytes.fromhex("80 40 41 40"))
    frame(motors=b"\xcc\0", report=False)
    frame(motors=b"\xcc\xcc")
    controls.grips(bytes((141, 179)), (109, 206))
    require(si.contents() == saved, "USB traffic changed NOR")
    hci = [event for event in events if event[0] != "led"]
    if early:
        require(not hci, "Configured cable opened Bluetooth")
    else:
        check_hci(hci, 18, 3 if paired else 1)  # SI PENDING_CONNECT or PENDING_PAIR
    require(len(requests) == (35 if paired else 31) and link.bus.clocks == len(requests)*64,
            "SPI transfer lengths")
    if reset:
        # A second boot with the cable removed must not start pairing again.
        again = processor(source)
        again.launch_without_profile(saved, (), trim_address=None)
        require(again.contents() == saved, "Consumed pairing request was rewritten")
    return dict(requests=requests, replies=link.bus.replies, control=control, reports=reports,
                events=events, nor=saved)


def compare(main, elf, app):
    main = Path(main).read_bytes()
    factory, image = images(elf, app)
    for paired in (False, True):
        for early in (True, False):
            original = run(main, factory, paired, early)
            rebuilt = run(main, image, paired, early)
            for kind, expected in original.items():
                require(rebuilt[kind] == expected, f"Switch {kind} (paired={paired}, early={early})")
            print(f"ARM Switch paired={paired}, USB before SELECT={early}, "
                  f"{len(original['replies'])} SPI bytes and {len(original['reports'])} EP1 reports agree")


if __name__ == "__main__":
    compare(*sys.argv[1:])
