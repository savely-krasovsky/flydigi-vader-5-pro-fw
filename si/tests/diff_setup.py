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

    def setup(kind, command, value, length, index=0, state=4, request=REQUEST):
        initial = rng.randbytes(512)
        flags = rng.getrandbits(32)
        for cpu in pair.both:
            cpu.store(WORK, initial)
            cpu.write(CONTROLLER+328, "I", flags)
            cpu.write(CONTROLLER+48, "B", 1)
            cpu.write(DEVICE, "BBHIIIIBBBB", 7, 3, 0x5454, WORK, WORK+64, 0, 0, state, 2, 0, 0)
            cpu.write(request, "BBHHH", kind, command, value, index, length)
        try:
            pair.call(name, address, DEVICE, request, result=True)
        except AssertionError as error:
            raise AssertionError(f"{mode=} {kind=:x} {command=:x} {value=:x} {length=} "
                                 f"{index=} {state=} {request=:x}") from error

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
    for mode, interface in ((10, 6), (12, 5)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+92, "B", mode)
            cpu.write(INDEX, "I", interface)
            cpu.write(WORK+584, "I", 0)
            cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), stop)
            try:
                cpu.call(cpu.symbols.get("hid_configure", 0x1E003D2), 0, DATA, INDEX)
            except InvalidSlot:
                require(cpu.read(INDEX, "I") == (6,), "Rejected HID interface")
                reset = cpu.symbols.get("hid_reset", 0x1E00788) if interface == 5 else 0
                require(cpu.read(WORK+584, "I") == (reset,), "Last accepted reset slot")
            else:
                raise AssertionError("HID registration accepted interface six")
        pair.check("Rejected HID slot")
    return pair.results()


def compare_standard(elf, app):
    from diff_endpoint import STATE

    replacement = None
    pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (STATE, 512)), Endpoint)
    for cpu in pair.both:
        cpu.write(DEVICE+4, "I", WORK)
        cpu.write(CONTROLLER+384, "I", STATE)
        for symbol, pc in (("p33_reset", 0x198), ("task_delay", 0x1908),
                           ("bluetooth_disconnect", 0x1E01D38)):
            def observe(arg, *_, c=cpu, name=symbol):
                c.events.append((name, arg if name == "task_delay" else None))
                if name == "task_delay" and replacement is not None:
                    c.write(REQUEST+2, "HHH", replacement, 0, 40)
            cpu.hook(cpu.symbols.get(symbol, pc), observe)
    for power in (0, 1, 64, 255):
        pair.call("usb_write_power", 0x1E0192C, power)
        pair.call("usb_read_power", 0x1E01D52, result=True)
        pair.call("usb_enable_events", 0x1E01944, power)

    def request(kind, command, value=0, index=0, length=2, state=4):
        for cpu in pair.both:
            cpu.write(DEVICE+1, "B", 0)
            cpu.write(DEVICE+20, "B", state)
            cpu.write(REQUEST, "BBHHH", kind, command, value, index, length)
        return pair.call("usb_standard", 0x1E01D6A, DEVICE, REQUEST, result=True)

    for mode, pending, connected, length in product((10, 11, 12, 18), range(2), range(2),
                                                      (0, 8, 18, 63, 64, 255)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+92, "B", mode)
            cpu.write(CONTROLLER+340, "B", pending)
            cpu.write(CONTROLLER+440, "B", connected)
        request(0x80, 6, 0x100, length=length)
        reset = (length == 8 and mode != 18) or (length == 64 and pending)
        expected = ([("bluetooth_disconnect", None)] if connected else []) + [
            ("task_delay", 1), ("p33_reset", None)]
        require(pair.factory.events == (expected if reset else []), "USB mode detection")

    # The mode detection delay can yield to another EP0 SETUP. The string
    # selector and transfer length come from the shared request after it resumes.
    for length, state, replacement in product((8, 64), (2, 3, 4), (0x307, 0x308, 0x309, 0x30a)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+92, "B", 10)
            cpu.write(CONTROLLER+340, "B", 1)
            cpu.write(CONTROLLER+440, "B", 0)
            cpu.store(WORK, bytes(40))
        handled = request(0x80, 6, 0x100, length=length, state=state)
        expected = state != 2 and replacement in (0x308, 0x309)
        require(handled == expected, "String selection after mode detection")
        if expected:
            descriptor = b"\x28\x03" + "Wireless Controller".encode("utf-16le")
            require(pair.factory.load(WORK, 40) == descriptor, "String transfer after mode detection")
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
        phase = 0
        if ep and state in (2, 3, 4) and cmd in (0, 1, 3):
            accepted = ep == 2 or (ep == 1 and bits & 0x80)
            phase = 1 if cmd == 0 and state == 4 and accepted else 3
        for cpu in pair.both:
            require(cpu.read(DEVICE + 1, "B") == (phase,), "Endpoint status phase")
            expected = bytes(2) if phase == 1 else b"\xa5\x5a"
            require(cpu.load(WORK, 2) == expected, "Endpoint status word")
    for kind, cmd, length in product((0, 0x80, 0x81, 0x9f), (0, 1, 8, 9), (0, 1, 4)):
        for mode in (10, 11, 12, 18):
            for cpu in pair.both:
                cpu.write(CONTROLLER+92, "B", mode)
                cpu.write(CONTROLLER+328, "I", 0)
            request(kind, cmd, length=length)
    return pair.results()


def compare_config(elf, app):
    pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (DATA, 640)), Endpoint)
    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("p33_reset", 0x198), lambda *_, c=cpu: c.events.append("reset"))

    # Registration accepts one more slot than descriptor generation.
    # The first flash word changes on slot five and survives a table clear.
    table = CONTROLLER + 880
    for cpu in pair.both:
        cpu.store(table, b"\xa5" * 28)
    for slot in (*range(8), 0xffffffff):
        builder = 0x1df0240 + 4 * slot if slot <= 5 else 0
        pair.call("usb_set_part", 0x1E01864, 0, slot, builder, result=True)
        for cpu in pair.both:
            expected = 0xa5a5a5a5 if slot < 5 else 0x1df0254
            require(cpu.read(table + 20, "II") == (expected, 0xa5a5a5a5),
                    "USB slot five overlaps only the flash reference word")
            if slot > 5:
                require(cpu.load(table, 20) == bytes(20), "USB callback table cleared")
    for mode, members in product((10, 11, 12, 18), ((), ("hid",), ("mass",),
                                                    ("hid", "mass"), ("mass", "hid"))):
        for cpu in pair.both:
            cpu.write(CONTROLLER+92, "B", mode)
            cpu.store(DATA, bytes([0xff])*640)
            cpu.store(WORK, bytes(584))
        pair.call("usb_set_part", 0x1E01864, 0, 6, 0, result=True)
        for index, member in enumerate(members):
            factory = 0x1E003D2 if member == "hid" else 0x1E00B18
            rebuilt = pair.rebuilt.symbols[member+"_configure"]
            pair.factory.call(0x1E01864, 0, index, factory)
            pair.rebuilt.call("usb_set_part", 0, index, rebuilt)
            pair.check("install USB configuration part")
        length = pair.call("usb_configuration", 0x1E018BC, 0, DATA, result=True)
        total, interfaces = pair.factory.read(DATA+2, "HB")
        require(total == length and interfaces == len(members)+(mode == 12 and "hid" in members),
                "Configuration descriptor header")
        offset = 0
        while offset < total:
            size, = pair.factory.read(DATA+offset, "B")
            require(size >= 2, "USB descriptor size")
            offset += size
        require(offset == total, "Interface descriptor boundary")
    for amount in (0, 503, 504):
        for cpu in pair.both:
            cpu.write(CONTROLLER+880, "II", 0x1df0280, 0)
            cpu.hook(0x1df0280, lambda *_, n=amount: n)
        size = pair.call("usb_configuration", 0x1E018BC, 0, DATA, result=True)
        require(size == (512 if amount == 503 else 0), "Configuration limit")
        require(pair.factory.events == ([] if amount else ["reset"]), "Empty descriptor reset")
    return pair.results()
