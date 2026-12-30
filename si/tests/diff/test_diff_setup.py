"""USB setup routing at the primary and secondary HID interfaces."""

from itertools import product
from random import Random

import pytest

from addresses import at, field, size
from board import CONTROLLER, controller
from machine import require
from test_diff_endpoint import DATA, STATE, Endpoint
from test_diff_usb import UsbCallbacks
from usb import ADDRESS, DEVICE, WORK

REQUEST = WORK + field("UsbWorkspace.request")
INDEX = DATA+160


def test_setup(elf, app):
    pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (DATA, 164)), Endpoint)
    rng = Random(0x1E003D2)
    for mode, interface in product((10, 11, 12, 18), range(4)):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", mode)
            cpu.write(controller("flags"), "I", 0xffffffff)
            cpu.store(DATA, bytes([0xa5])*160)
            cpu.write(INDEX, "I", interface)
        length = pair.call("hid_configure", 0, DATA, INDEX, result=True)
        require(length == (130 if mode == 10 else 32), "HID interface length")
        require(pair.factory.read(INDEX, "I")[0] == interface+1+(mode == 12), "HID slots")
        pair.call("hid_reset", DEVICE, interface)

    def setup(kind, command, value, length, index=0, state=4, request=REQUEST):
        initial = rng.randbytes(512)
        flags = rng.getrandbits(32)
        for cpu in pair.both:
            cpu.store(WORK, initial)
            cpu.write(controller("flags"), "I", flags)
            cpu.write(controller("mode_hold"), "B", 1)
            cpu.write(DEVICE, "BBHIIIIBBBB", 7, 3, 0x5454, WORK, WORK+64, 0, 0, state, 2, 0, 0)
            cpu.write(request, "BBHHH", kind, command, value, index, length)
        try:
            pair.call(name, DEVICE, request, result=True)
        except AssertionError as error:
            raise AssertionError(f"{mode=} {kind=:x} {command=:x} {value=:x} {length=} "
                                 f"{index=} {state=} {request=:x}") from error

    for name, mode in product(("hid_setup", "hid_aux_setup"), (10, 11, 12, 18)):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", mode)
        for state, length, request in product((1, 2, 3, 4), (0, 1), range(13)):
            setup(0x81, request, 0, length, state=state)
        for desc, index, length in product((0x21, 0x22, 0x23), (0, 1, 3, 5),
                                           (0, 1, 9, 120, 187, 203, 255)):
            setup(0x81, 6, desc << 8, length, index)
        for command, length in product(range(12), (0, 1, 64)):
            setup(0x21, command, 0x0201, length)
        for report, length in product(range(5), (0, 1, 8, 9, 63, 64, 65)):
            setup(0xa1, 1, report << 8, length)
        for command, value, length in product((1, 2, 0x90), (0, 0x100, 0x200),
                                              (0, 7, 8, 19, 20, 39, 40, 255, 256, 0xffff)):
            setup(0xc1, command, value, length)
        setup(0xe1, 1, 0, 64)

        # Use the same EP0 storage for the request and reply to expose which
        # fields SI samples before and after the template copy.
        for length in (0, 7, 8, 9, 20, 40, 64, 255, 256, 263, 511):
            setup(0x81, 6, 0x2100, length, index=3, request=WORK)
            for report in (1, 3):
                setup(0xa1, 1, report << 8, length, request=WORK)
            for command, value in ((1, 0), (1, 0x100), (0x90, 0)):
                setup(0xc1, command, value, length, request=WORK)

    class InvalidSlot(Exception):
        pass

    def stop(*_):
        raise InvalidSlot

    # Slot five still accepts the primary handler and reset callback.
    # Composite HID then tries slot six and stops inside the assertion hook.
    last_reset = WORK + field("UsbWorkspace.reset") + 5*4
    for mode, interface in ((10, 6), (12, 5)):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", mode)
            cpu.write(INDEX, "I", interface)
            cpu.write(last_reset, "I", 0)
            cpu.hook("cpu_assert_debug", stop)
            with pytest.raises(InvalidSlot):
                cpu.call("hid_configure", 0, DATA, INDEX)
            require(cpu.read(INDEX, "I") == (6,), "Rejected HID interface")
            reset = cpu.symbols["hid_reset"] if interface == 5 else 0
            require(cpu.read(last_reset, "I") == (reset,), "Last accepted reset slot")
        pair.check("Rejected HID slot")
    return pair.results()


def test_standard(elf, app):
    class LiveMode(Endpoint):
        after_ep1 = None

        def mmio(self, address, width, write, value):
            if write and address == ADDRESS + 4 and self.after_ep1 is not None:
                self.write(controller("mode"), "B", self.after_ep1)
                self.after_ep1 = None
            return super().mmio(address, width, write, value)

    replacement = None
    phase = DEVICE + field("UsbDevice.phase")
    pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (STATE, 512)), LiveMode)
    for cpu in pair.both:
        cpu.write(DEVICE + field("UsbDevice.buffer"), "I", WORK)
        cpu.write(controller("endpoints"), "I", STATE)
        for symbol in ("p33_soft_reset", "os_time_dly", "bluetooth_disconnect"):
            def observe(arg, *_, c=cpu, name=symbol):
                c.events.append((name, arg if name == "os_time_dly" else None))
                if name == "os_time_dly" and replacement is not None:
                    c.write(REQUEST + field("UsbRequest.value"), "HHH", replacement, 0, 40)
            cpu.hook(symbol, observe)
    for power in (0, 1, 64, 255):
        pair.call_port("usb_write_power", power)
        pair.call_port("usb_read_power", result=True)
        pair.call_port("usb_write_intr_usbe", power)

    def request(kind, command, value=0, index=0, length=2, state=4):
        for cpu in pair.both:
            cpu.write(phase, "B", 0)
            cpu.write(DEVICE + field("UsbDevice.state"), "B", state)
            cpu.write(REQUEST, "BBHHH", kind, command, value, index, length)
        return pair.call("usb_standard", DEVICE, REQUEST, result=True)

    for mode, pending, connected, length in product((10, 11, 12, 18), range(2), range(2),
                                                      (0, 8, 18, 63, 64, 255)):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", mode)
            cpu.write(controller("link_pending"), "B", pending)
            cpu.write(controller("disconnect_pending"), "B", connected)
        request(0x80, 6, 0x100, length=length)
        reset = (length == 8 and mode != 18) or (length == 64 and pending)
        expected = ([("bluetooth_disconnect", None)] if connected else []) + [
            ("os_time_dly", 1), ("p33_soft_reset", None)]
        require(pair.factory.events == (expected if reset else []), "USB mode detection")

    # The mode detection delay can yield to another EP0 SETUP. The string
    # selector and transfer length come from the shared request after it resumes.
    for length, state, replacement in product((8, 64), (2, 3, 4), (0x307, 0x308, 0x309, 0x30a)):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", 10)
            cpu.write(controller("link_pending"), "B", 1)
            cpu.write(controller("disconnect_pending"), "B", 0)
            cpu.store(WORK, bytes(40))
        handled = request(0x80, 6, 0x100, length=length, state=state)
        expected = state != 2 and replacement in (0x308, 0x309)
        require(handled == expected, "String selection after mode detection")
        if expected:
            descriptor = b"\x28\x03" + "Wireless Controller".encode("utf-16le")
            require(pair.factory.load(WORK, 40) == descriptor,
                    "String transfer after mode detection")
    replacement = None

    for state, value, length in product((2, 3, 4), (0, 0x304, 0x307, 0x308, 0x309, 0x30a),
                                        (0, 1, 16, 40, 255)):
        request(0x80, 6, value, length=length, state=state)
    # Only the low endpoint nibble and the IN bit affect this filter.
    # GET_STATUS accepts EP1 IN and either direction of EP2. Both feature
    # requests stall on nonzero endpoints in all three enumeration states.
    for state, bits, ep, cmd in product(range(6), (0, 0x80, 0xa570, 0xa5f0), range(16),
                                        (0, 1, 2, 3, 6)):
        for cpu in pair.both:
            cpu.store(WORK, b"\xa5\x5a")
        handled = request(0x82, cmd, index=ep | bits, state=state)
        require(handled == bool(ep), "EP0 bypasses the board filter")
        reply = 0
        if ep and state in (2, 3, 4) and cmd in (0, 1, 3):
            accepted = ep == 2 or (ep == 1 and bits & 0x80)
            reply = 1 if cmd == 0 and state == 4 and accepted else 3
        for cpu in pair.both:
            require(cpu.read(phase, "B") == (reply,), "Endpoint status phase")
            expected = bytes(2) if reply == 1 else b"\xa5\x5a"
            require(cpu.load(WORK, 2) == expected, "Endpoint status word")
    for kind, cmd, length in product((0, 0x80, 0x81, 0x9f), (0, 1, 8, 9), (0, 1, 4)):
        for mode in (10, 11, 12, 18):
            for cpu in pair.both:
                cpu.write(controller("mode"), "B", mode)
                cpu.write(controller("flags"), "I", 0)
            request(kind, cmd, length=length)

    # SET_CONFIGURATION samples the mode after assigning EP1 IN its DMA buffer.
    for before, after in ((10, 12), (12, 10), (18, 12), (12, 18)):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", before)
            cpu.after_ep1 = after
            cpu.regs[ADDRESS + 12] = 0
        request(0, 9, value=1, length=0)
        for cpu in pair.both:
            require(cpu.after_ep1 is None, "EP1 IN opened")
            expected = cpu.symbols["usb_aux_tx"] if after == 12 else 0
            require(cpu.regs[ADDRESS + 12] == expected, "EP2 IN follows the new mode")
    return pair.results()


def test_config(elf, app):
    pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (DATA, 640)), Endpoint)
    for cpu in pair.both:
        cpu.hook("p33_soft_reset", lambda *_, c=cpu: c.events.append("reset"))

    # Registration accepts one more slot than descriptor generation.
    # The first flash word changes on slot five and survives a table clear.
    table = controller("usb_parts")
    for cpu in pair.both:
        cpu.store(table, b"\xa5" * 28)
    for slot in (*range(8), 0xffffffff):
        builder = 0x1df0240 + 4 * slot if slot <= 5 else 0
        for cpu in pair.both:
            cpu.call("usb_set_part", 0, slot, builder)
        # Slot five of the factory image lies in the state of the flash.
        overlap = 0x1df0254 if slot == 5 else 0xa5a5a5a5
        require(pair.factory.read(controller("flash_device"), "II") == (overlap, 0xa5a5a5a5),
                "USB slot five overlaps only the flash reference word")
        # SI keeps the sixth callback separate from the flash device.
        if slot >= 5:
            require(pair.rebuilt.read(controller("usb_registration") + 20, "I") == (builder,),
                    "Separate USB registration slot is set and cleared")
        pair.factory.write(controller("flash_device"), "I", 0xa5a5a5a5)
        pair.check("usb_set_part")
        for cpu in pair.both:
            if slot > 5:
                require(cpu.load(table, 20) == bytes(20), "USB callback table cleared")
    for mode, members in product((10, 11, 12, 18), ((), ("hid",), ("mass",),
                                                    ("hid", "mass"), ("mass", "hid"))):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", mode)
            cpu.store(DATA, bytes([0xff])*640)
            cpu.store(WORK, bytes(size("UsbWorkspace")))
        pair.call("usb_set_part", 0, 6, 0, result=True)
        for index, member in enumerate(members):
            for cpu in pair.both:
                cpu.call("usb_set_part", 0, index, at(f"{member}_configure"))
            pair.check("install USB configuration part")
        length = pair.call("usb_configuration", 0, DATA, result=True)
        total, interfaces = pair.factory.read(DATA+2, "HB")
        require(total == length and interfaces == len(members)+(mode == 12 and "hid" in members),
                "Configuration descriptor header")
        # bMaxPower uses units of 2 mA. Composite mode advertises 350 mA
        # regardless of which classes supplied the interface descriptors.
        milliamps = 350 if mode == 12 else 500
        for cpu in pair.both:
            require(cpu.read(DATA+7, "BB") == (0x80, milliamps // 2),
                    "Bus-powered gamepad configuration")
        offset = 0
        while offset < total:
            length, = pair.factory.read(DATA+offset, "B")
            require(length >= 2, "USB descriptor size")
            offset += length
        require(offset == total, "Interface descriptor boundary")
    for amount in (0, 503, 504):
        for cpu in pair.both:
            cpu.write(controller("usb_parts"), "II", 0x1df0280, 0)
            cpu.hook(0x1df0280, lambda *_, n=amount: n)
        length = pair.call("usb_configuration", 0, DATA, result=True)
        require(length == (512 if amount == 503 else 0), "Configuration limit")
        require(pair.factory.events == ([] if amount else ["reset"]), "Empty descriptor reset")
    return pair.results()
