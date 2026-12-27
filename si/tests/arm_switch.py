"""Use Main's NS cable path to run two independent SI images from reset."""

import sys
from pathlib import Path
from struct import pack

from board import CONTROLLER, TX, packet
from boot_contract import interrupt, prepare_loader
from charge_cycle import TIMER1_IRQ, wake
from charging import DETECT, LDO5V, LVCMP
from diff_dongle import check_hci
from diff_endpoint import TX as TX_CSR
from diff_usb_irq import TX_DMA
from files import entry
from first_boot import ADDRESS, FORMAT, TRIM
from interop import ArmBus, ScheduledCompanion, init_identity
from machine import reference, require
from nor import MAPPED, VM_DATA
from usb import COUNT
from usb_start import SILENT, enumerate_switch, stage_output, start_reports, usb_irq

from elf import field, sym
from test_command import Firmware, PACKET

IDENTIFY = packet(0x23, b"\x28\x72\x82\x14\x20" + bytes(range(11)))
# The order in Main's MappedControls is A B X Y LB RB - + LS RS U D L R.
# Each pair gives the SPI mask bit and the bit in the three Switch button bytes.
BUTTONS = ((5, 2), (4, 3), (8, 0), (7, 1), (10, 22), (11, 6), (6, 8),
           (9, 9), (14, 11), (15, 10), (0, 17), (2, 16), (3, 19), (1, 18))


def cable_tick(si):
    for _ in range(5):
        interrupt(si, TIMER1_IRQ)


def restart(si, source):
    """Reapply power with the cable present. Only the NOR contents survive."""
    require(si.load(VM_DATA+64, 8) == entry(121, b"\x53\x12\0\x01"), "Pairing request in VM")
    new = ScheduledCompanion(**source)
    new.store(MAPPED, si.contents())
    for reg in (LDO5V, LVCMP):
        new.p33.regs[reg] = new.p33.regs.get(reg, 0) | DETECT
    prepare_loader(new)
    new.dispatch(True, None, oscillator_saved=False)
    hci = new.start_host(18, 1)
    require(new.load(VM_DATA+72, 8) == entry(121, bytes(4)), "Consume pairing request")
    require(new.load(CONTROLLER+682, 13) == bytes(13), "Volatile serial after reset")
    return new, hci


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


def run(main, paired, early, **source):
    si = ScheduledCompanion(**source)
    arm = Firmware(main)
    arm.cpu.mem_map(0x40011000, 4096)  # GPIOC
    bus = ArmBus(arm.cpu, si)
    info = init_identity(arm)
    arm.call(sym("status_mode"), 5)  # CONNECTION_SWITCH
    arm.call(sym("status_transport"), 0)  # TRANSPORT_CABLE
    arm.call(sym("status_percent"), 77)
    if paired:
        arm.cpu.mem_write(arm.call(sym("settings"))+field("Settings.global.pairing")+1, b"\x01")
    control, reports, events, waits = [], [], [], []

    def pulse(**pending):
        usb_irq(si, **pending)
        control.extend(si.control_packets)
        return b"".join(si.control_packets)

    def elapse():
        for _ in range(10):
            arm.call(sym("timebase_tick"))
        return arm.call(sym("ticks"))

    def delay(ms):
        waits.append(ms)
        if ms == 300:  # Main has restored board power.
            si.launch_without_profile(None, FORMAT + ADDRESS + TRIM, trim_address=VM_DATA+4)
            si.checkpoints = None
            wake(si, True, True, full=False)
            for _ in range(11):
                cable_tick(si)
                events.extend(si.next_frame())
            if early:
                enumerate_switch(si, pulse)

    arm.stub(sym("delay_ms"), delay, 1)
    require(arm.call(sym("start_io"), arm.call(sym("device_status")), limit=10000000) == 1,
            "Main output transition")
    require(waits == [500, 300] and arm.call(sym("board_output_mode")) == 3, "Switch power cycle")
    version = info + field("DeviceInfo.main_version")
    require(arm.cpu.mem_read(version, 4) == b"\x28\x72\x05\x36", "Main and SI versions")
    action = 1 if paired else 2  # Main CONNECT or PAIR
    require(si.requests == [IDENTIFY, packet(0x20, bytes((1, action)))], "Main output selection")
    reset = not early and not paired
    require(bool(si.p33.regs.get(0xA0, 0) & 16) == reset, "P33 reset on pairing")
    requests = si.requests
    inputs = PACKET + 128
    if reset:
        si, packets = restart(si, source)
        events.extend(packets)
        bus.si = si
        si.requests = requests  # Keep the external bus log across the reset.
        for _ in range(11):
            elapse()
            arm.call(sym("display_poll"), inputs, limit=10000000)
            require(len(requests) == 2, "No SPI clocks during pairing restart")
            cable_tick(si)
            events.extend(si.next_frame())
    if not early:
        enumerate_switch(si, pulse)
    saved = si.contents()

    mapped = inputs + field("Inputs.controls.mapped")
    arm.cpu.mem_write(inputs+field("Inputs.controls.mapped.valid"), b"\x01")

    def output(data):
        stage_output(si, data)
        pulse(tx=0, rx=4)
        require(si.read(CONTROLLER, "B") == (1,), "Switch inbox")

    def frame(mask=0, spi=0, *, triggers=(0, 0), motion=None, motors=bytes(2), report=True):
        cable_tick(si)
        ms = elapse()
        arm.cpu.mem_write(mapped, pack("<H4hBB", mask, -256, 0, -256, 0, *triggers))
        arm.cpu.mem_write(inputs + field("Inputs.controls.imu_valid"), bytes([motion is not None]))
        if motion is not None:
            arm.cpu.mem_write(inputs + field("Inputs.raw.gyro"), pack("<6h", *motion))
        arm.call(sym("companion_reports_update"), inputs, limit=50000)
        start = len(requests)
        arm.call(sym("display_poll"), inputs, limit=10000000)
        # CompanionInput comes first in the frame, immediately before the output.
        result = arm.cpu.mem_read(inputs, field("Inputs.output"))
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
            sample = pack("<5BIB", 77, 127, 127, 127, 127, buttons, 0) + imu + bytes(triggers)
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
    for bit, (spi, hid) in enumerate(BUTTONS):
        data = frame(1 << bit, 1 << spi)
        require(data[0] == 0x30 and data[3:6] == (0x8000 | 1 << hid).to_bytes(3, "little"),
                f"Switch button {bit}")
    check_motion(output, frame)
    output(bytes.fromhex("10 00 80 40 41 40") + SILENT)
    frame(report=False)
    frame(motors=b"\xcc\0")
    require(si.contents() == saved, "USB traffic changed NOR")
    hci = [event for event in events if event[0] != "led"]
    if early:
        require(not hci, "Configured cable opened Bluetooth")
    else:
        check_hci(hci, 18, 3 if paired else 1)  # SI PENDING_CONNECT or PENDING_PAIR
    require(len(requests) == (33 if paired else 29) and bus.clocks == len(requests)*64,
            "SPI transfer lengths")
    if reset:
        # A second boot with the cable removed must not start pairing again.
        again = ScheduledCompanion(**source)
        again.launch_without_profile(saved, (), trim_address=None)
        require(again.contents() == saved, "Consumed pairing request was rewritten")
    return dict(requests=requests, replies=bus.replies, control=control, reports=reports,
                events=events, nor=saved)


def compare(main, elf, app):
    main = Path(main).read_bytes()
    app = reference(app)
    for paired in (False, True):
        for early in (True, False):
            original = run(main, paired, early, app=app)
            rebuilt = run(main, paired, early, elf=elf)
            for kind, expected in original.items():
                require(rebuilt[kind] == expected, f"Switch {kind} (paired={paired}, early={early})")
            print(f"ARM Switch paired={paired}, USB before SELECT={early}, "
                  f"{len(original['replies'])} SPI bytes and {len(original['reports'])} EP1 reports agree")


if __name__ == "__main__":
    compare(*sys.argv[1:])
