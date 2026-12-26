"""Compare Switch reports at the HCI callback and USB EP1 DMA register."""

from itertools import product
from random import Random

from board import CONTROLLER, HCI_SEND
from diff_endpoint import BUFFER, STATE, Endpoint
from diff_usb import UsbPair
from machine import require


class Reports(Endpoint):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.auto_ack = True
        self.hook(HCI_SEND, self.transmit)
        self.write(0xE578, "I", HCI_SEND)

    def transmit(self, kind, address, size, _):
        require(kind == 2 and size in (58, 371), "Switch ACL length")
        self.events.append(self.load(address, size))


def checksum(data):
    crc = 0
    for value in data:
        crc ^= value
        for _ in range(8):
            crc = ((crc << 1) ^ (7 if crc & 128 else 0)) & 255
    return crc


def compare(elf, app):
    rng = Random(0x1E0724A)
    pair = UsbPair(elf, app, ((CONTROLLER, 5924), (STATE, 512), (0x28000, 0x3f00)), Reports)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.write(CONTROLLER+384, "I", STATE)
    pair.call("usb_open_endpoint", 0x1E00C7E, 129, 3, 0, BUFFER)
    for charge, level, imu, wired, link, suspended in product(
            (0, 1), (0, 1, 2), (0, 1), (0, 1), (0, 1), (0, 1)):
        data = bytearray(rng.randbytes(5924))
        data[516], data[53], data[129] = charge, level, imu
        data[520], data[224], data[96] = wired, link, suspended
        for cpu in pair.both:
            cpu.store(CONTROLLER, data)
            cpu.write(CONTROLLER+384, "I", STATE)
            cpu.packets.clear()
        pair.call("switch_send_standard", 0x1E0724A, budget=50000)
        a, b = pair.both
        require(a.packets == b.packets, "Switch EP1 bytes")
        if wired:
            require(not a.events and len(a.packets) == int(link and not suspended), "USB route")
            standard = a.packets[0] if a.packets else None
            if standard:
                require(len(standard) == 64 and standard[49:] == bytes(15), "USB padding")
        else:
            require(not a.packets and len(a.events) == 1, "HCI route")
            standard = a.events[0][9:]
        pair.call("switch_send_extended", 0x1E058A2, budget=50000)
        report = a.events[0][9:]
        require(len(report) == 362 and report[0] == 0x31 and report[49:-1] == data[4364:4676],
                "Extended report body")
        require(report[-1] == checksum(report[49:-1]), "MCU CRC-8")
        if standard:
            require(standard[0] == 0x30 and standard[1:13] == report[1:13], "Shared input")
            require(standard[13:49] == (report[13:49] if imu else bytes(36)), "Motion history")
    return pair.results()


def compare_mcu(elf, app):
    from diff_kernel import KernelPair

    rng = Random(0x1E05986)
    pair = KernelPair(elf, app, ((CONTROLLER, 6712),))
    buffer = CONTROLLER+4364

    def response():
        pair.call("switch_mcu_response", 0x1E05986, budget=7000)
        return pair.factory.load(buffer, 312)

    for command, phase, flags, block in product(
            (*range(9), 0xff), (0, 1, 2, 3, 4, 5), range(4), (0, 1, 134, 135)):
        data = bytearray(rng.randbytes(6712))
        data[108], data[109], data[113] = command, rng.randrange(9), rng.randrange(8)
        data[114], data[115], data[332] = block, phase, flags << 4
        for cpu in pair.both:
            cpu.store(CONTROLLER, data)
        result = response()
        if command == 6 and phase == 2 and block:
            start = 6172 + (block-1)*4
            require(result[67:71] == data[start:start+4], "One-based page selector")
    data = bytearray(rng.randbytes(6712))
    data[108], data[114], data[115] = 6, 0, 0
    for cpu in pair.both:
        cpu.store(CONTROLLER, data)
    for _ in range(2):
        require(response()[7] == 2, "Polling before tag data")
    first, second = response(), response()
    require(first[67:] + second[7:302] == data[6172:], "Complete synthetic 135-page tag")
    require(response()[7] == 4, "Read complete")
    return pair.results()
