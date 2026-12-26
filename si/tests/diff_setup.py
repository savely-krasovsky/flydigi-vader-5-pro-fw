"""USB setup routing at the primary and secondary HID interfaces."""

from itertools import product
from random import Random

from board import CONTROLLER
from diff_endpoint import DATA, Endpoint
from diff_usb import UsbCallbacks
from machine import require
from usb import DEVICE, WORK

REQUEST = WORK+536
INDEX = DATA+160


def compare(elf, app):
    pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (DATA, 164)), Endpoint)
    rng = Random(0x1E003D2)
    for mode, interface in product((10, 11, 12, 18), range(4)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+92, "B", mode)
            cpu.write(CONTROLLER+328, "I", 0xffffffff)
            cpu.store(DATA, bytes([0xa5])*160)
            cpu.write(INDEX, "I", interface)
        size = pair.call("hid_configure", 0x1E003D2, 0, DATA, INDEX, result=True)
        require(size == (130 if mode == 10 else 32), "HID interface length")
        require(pair.factory.read(INDEX, "I")[0] == interface+1+(mode == 12), "HID slots")
        pair.call("hid_reset", 0x1E00788, DEVICE, interface)

    def setup(kind, command, value, length, index=0, state=4):
        initial = rng.randbytes(512)
        flags = rng.getrandbits(32)
        for cpu in pair.both:
            cpu.store(WORK, initial)
            cpu.write(CONTROLLER+328, "I", flags)
            cpu.write(CONTROLLER+48, "B", 1)
            cpu.write(DEVICE, "BBHIIIIBBBB", 7, 3, 0x5454, WORK, WORK+64, 0, 0, state, 2, 0, 0)
            cpu.write(REQUEST, "BBHHH", kind, command, value, index, length)
        try:
            pair.call(name, address, DEVICE, REQUEST, result=True)
        except AssertionError as error:
            raise AssertionError(f"{mode=} {kind=:x} {command=:x} {value=:x} {length=} "
                                 f"{index=} {state=}") from error

    for (name, address), mode in product((("hid_setup", 0x1E004EE), ("hid_aux_setup", 0x1E007A2)),
                                          (10, 11, 12, 18)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+92, "B", mode)
        for state, length, request in product((1, 2, 3, 4), (0, 1), range(13)):
            setup(0x81, request, 0, length, state=state)
        for desc, index, length in product((0x21, 0x22, 0x23), (0, 1, 3, 5), (0, 1, 9, 120, 187, 203, 255)):
            setup(0x81, 6, desc << 8, length, index)
        for command, length in product(range(12), (0, 1, 64)):
            setup(0x21, command, 0x0201, length)
        for report, length in product(range(5), (0, 1, 8, 9, 63, 64, 65)):
            setup(0xa1, 1, report << 8, length)
        for command, value, length in product((1, 2, 0x90), (0, 0x100, 0x200),
                                              (0, 7, 8, 19, 20, 39, 40, 255, 256, 0xffff)):
            setup(0xc1, command, value, length)
        setup(0xe1, 1, 0, 64)
    return pair.results()
