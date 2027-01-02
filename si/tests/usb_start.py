"""Enumerate the live USB device and exchange Switch reports after a cold restart."""

from struct import pack

from addresses import field, size
from board import CONTROLLER, controller, packet
from boot_contract import check_board, interrupt
from charge_cycle import charge_frame, power_pointers, wake
from pointers import moved_pointers
from machine import require
from test_diff_dongle import compare_state
from test_diff_endpoint import TX
from test_diff_usb_irq import IRQ, RX_DMA, TX_DMA, check_hid_dma
from usb import ADDRESS, COUNT


SILENT = bytes.fromhex("00 01 40 40")


def usb_irq(cpu, *, bus=0, tx=1, rx=0, setup=None):
    """Raise the hardware pending bits. SI supplies the endpoint masks."""
    cpu.control_packets.clear()
    cpu.usb.update({2: tx, 3: 0, 4: rx, 5: 0, 6: bus})
    if tx:
        cpu.usb[0, TX] = int(setup is not None)
    if setup is not None:
        cpu.store(cpu.regs[ADDRESS], setup)
    interrupt(cpu, IRQ)


def enumerate_switch(cpu, pulse):
    work, = cpu.read(controller("usb"), "I")

    def request(kind, command, value, length):
        data = pulse(setup=pack("<BBHHH", kind, command, value, 0, length))
        for _ in range(10):
            if cpu.read(work + field("UsbWorkspace.device.phase"), "B") == (0,):
                return data
            data += pulse()
        raise AssertionError("Unfinished control transfer")

    pulse(bus=4, tx=0)
    device = request(0x80, 6, 0x100, 18)
    require(len(device) == 18 and device[8:12] == pack("<HH", 0x57E, 0x2009), "Switch VID/PID")
    request(0, 5, 17, 0)
    require(cpu.usb[0] == 0, "Address applied before status")
    pulse()
    require(cpu.usb[0] == 17, "Device address")
    header = request(0x80, 6, 0x200, 9)
    length = int.from_bytes(header[2:4], "little")
    config = request(0x80, 6, 0x200, length)
    require(length == len(config) == 41 and header == config[:9], "USB configuration")
    request(0, 9, 1, 0)
    require(cpu.read(work + field("UsbWorkspace.device.state"), "B") == (4,),
            "Configured USB device")
    require(len(request(0x81, 6, 0x2200, 255)) == 203, "HID descriptor")
    check_hid_dma(cpu)
    require(cpu.usb[9] & 4, "EP2 OUT enabled")


def stage_output(cpu, data):
    cpu.store(RX_DMA, data.ljust(64, b"\0"))
    cpu.usb.update({(2, 20): 1, (2, 22): 64, (2, 23): 0})


def start_reports(cpu, output, frame):
    require(frame()[:10] == b"\x81\x01\0\x03" + cpu.load(controller("local_address"), 6),
            "Address report")
    for command in (2, 3):
        output(bytes((0x80, command)))
        require(frame()[:2] == bytes((0x81, command)), "Handshake")
    for counter, (command, value) in enumerate(((3, 0x30), (0x48, 1))):
        output(bytes((1, counter)) + SILENT*2 + bytes((command, value)))
        ack = frame()
        require(ack[0] == 0x21 and ack[13:15] == bytes((0x80, command)), "Switch subcommand")


def compare_usb(original, rebuilt, pointers):
    pair = original, rebuilt
    pointers = power_pointers(rebuilt, pointers)
    saved = original.contents()

    def sample(buttons=0):
        return packet(0x24, bytes((78, 127, 127, 127, 127, buttons)) + bytes(18))

    # Only the P33 comparators change. app_core must attach the controller,
    # allocate its endpoints and workspace, arm EP0 and register the IRQ.
    for cpu in pair:
        wake(cpu, True, True, full=False)
    for _ in range(11):
        charge_frame(*pair, pointers, sample())
    port, = original.read(controller("usb_port_state"), "I")
    work, = original.read(controller("usb"), "I")
    require(port and original.read(controller("endpoints"), "I") == (port,) and
            work == port + field("UsbAllocation.workspace"),
            "USB allocation layout")
    for cpu in pair:
        check_board(cpu, usb=True)
        require(cpu.regs[ADDRESS] == cpu.at("control_dma") and cpu.usb[7] == 1,
                "Control endpoint")
    if pointers.fields:
        for pointer, name in ((work + field("UsbWorkspace.device.setup"), "usb_standard"),
                              (work + field("UsbWorkspace.handlers"), "hid_setup"),
                              (work + field("UsbWorkspace.reset"), "hid_reset"),
                              (controller("usb_rx[2]"), "hid_receive")):
            pointers.bind(pointer, original.at(name), rebuilt.at(name))

    whole = size("UsbAllocation")

    def check_port():
        expected = pointers.expected(port, original.load(port, whole))
        actual = rebuilt.load(port, whole)
        require(moved_pointers(port, expected, actual, rebuilt.image.moved) == actual,
                "USB endpoint table and workspace")
        require(original.usb == rebuilt.usb and original.transfers == rebuilt.transfers,
                "USB register transactions")

    def pulse(**pending):
        for cpu in pair:
            usb_irq(cpu, **pending)
        compare_state(*pair, pointers)
        check_port()
        require(original.control_packets == rebuilt.control_packets, "Control DMA packets")
        return b"".join(original.control_packets)

    check_port()
    enumerate_switch(original, pulse)
    check_hid_dma(rebuilt)

    def output(data):
        for cpu in pair:
            stage_output(cpu, data)
        pulse(tx=0, rx=4)
        require(original.read(CONTROLLER, "B") == (1,), "Switch inbox")

    def frame(buttons=0, *, motors=bytes(2), report=True):
        reply = charge_frame(*pair, pointers, sample(buttons))
        check_port()
        require(reply[10] == 2 and reply[12:14] == motors, "USB link and Main vibration")
        require(bool(original.usb[1, TX] & 1) == report, "EP1 packet ready")
        if report:
            require(original.regs[COUNT+4] == 64, "Switch packet size")
            data = original.load(TX_DMA, 64)
            require(data == rebuilt.load(TX_DMA, 64), "Switch IN packet")
            for cpu in pair:
                cpu.usb[1, TX] &= ~1  # The host consumed the DMA packet.
            return data

    start_reports(original, output, frame)
    for buttons, bit in ((1, 2), (4, 1), (0, 0)):
        data = frame(buttons)
        require(data[0] == 0x30 and data[5] == bit, "Main direction on Switch USB")
    output(bytes.fromhex("10 00 80 40 41 40") + SILENT)
    frame(report=False)
    frame(motors=bytes((204, 0)))
    require(original.contents() == rebuilt.contents() == saved, "USB session changed NOR")
    print("USB enumeration after charger wake, Switch directions and rumble back to Main match")
