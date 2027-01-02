"""Drive the real USB IRQ through EP0 setup, data, status and bus events."""

from functools import partial
from itertools import product
from random import Random
from struct import pack

from addresses import at, field, size
from board import CONTROLLER, CONTROLLER_SIZE, controller
from machine import MEMCPY, MEMSET, VECTORS, require
from test_diff_endpoint import ADDRESS, BUFFER, COUNT, STATE, TX, Endpoint
from test_diff_usb import UsbCallbacks
from usb import COMMAND, DEVICE, INDEX, READ, WORK

IRQ = 9
TX_DMA, RX_DMA = at("usb_bulk"), at("hid_rx")
PORT_WINDOWS = ((CONTROLLER, CONTROLLER_SIZE), (RX_DMA, size("hid_rx")),
                (at("control_dma"), size("control_dma")), (0x2cc00, 0x3380))
PHASE = DEVICE + field("UsbDevice.phase")
DEVICE_STATE = DEVICE + field("UsbDevice.state")
FLAGS = DEVICE + field("UsbDevice.flags")
REQUEST = WORK + field("UsbWorkspace.request")


class UsbControl:
    """Record control IN packets and acknowledge the EP0 FIFO flush."""

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.control_packets = []

    def mmio(self, address, width, write, value):
        if write and address == COUNT:
            self.control_packets.append(self.load(self.regs[ADDRESS], value))
        if not write and address == COMMAND and self.pending and self.pending & READ:
            if self.pending >> 8 & 63 == TX and self.usb.get(INDEX) == 0:
                if self.usb.get((0, TX)) == 0x60:
                    self.usb[0, TX] = 4
        return super().mmio(address, width, write, value)


class UsbPort(UsbControl, Endpoint):
    """USB register and interrupt model shared with the scheduled gamepad task."""

    def install(self):
        self.write(controller("endpoints"), "I", STATE)
        self.write(STATE, "I", BUFFER)
        self.regs[ADDRESS] = BUFFER
        self.write(DEVICE + field("UsbDevice.buffer"), "I", WORK)
        self.write(DEVICE_STATE, "B", 2)
        self.write(VECTORS+IRQ*4, "I", self.symbols["usb0_g_isr"])
        self.cpu.irq_config(IRQ, 1, 3)

    def stage_irq(self, bus=0, tx=1, rx=0, enabled=7, tx_mask=31, rx_mask=31):
        for reg, word in ((2, tx), (4, rx), (7, tx_mask), (9, rx_mask)):
            self.usb[reg], self.usb[reg+1] = word & 255, word >> 8
        self.usb.update({6: bus, 11: enabled})
        self.events.clear()
        self.control_packets.clear()

    def pulse(self, **status):
        self.stage_irq(**status)
        self.interrupt(IRQ, budget=40000)


class UsbIrq(UsbPort):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.next_address = None
        self.pending_address = None
        self.hook("p33_soft_reset", lambda *_: self.events.append("reset"))
        self.hook("os_time_dly",
                  lambda ticks, *_: self.events.append(("delay", ticks)))
        self.hook("bluetooth_disconnect",
                  lambda *_: self.events.append("disconnect"))
        self.observe_call("usb_ep0_Set_Stall", self.replace_address)

    def replace_address(self, *_):
        if self.pending_address is not None and self.read(PHASE, "B") == (4,):
            self.write(DEVICE, "B", self.pending_address)
            self.pending_address = None

    def run(self, count):
        # Update wValue as soon as the deferred-address flag becomes visible.
        if self.next_address is None:
            return super().run(count)
        steps = super().run(1)
        if self.read(FLAGS, "B")[0] & 2:
            self.write(WORK + field("UsbWorkspace.request.value"), "B", self.next_address)
            self.next_address = None
        return steps


class IrqPair(UsbCallbacks):
    def __init__(self, elf, app, *, install=True):
        super().__init__(elf, app, (*PORT_WINDOWS, (STATE, 1024)), UsbIrq)
        for cpu in self.both:
            if install:
                cpu.install()
            else:
                cpu.write(controller("usb"), "I", 0)
                cpu.start_stacks()

    def pulse(self, label, csr=0, **status):
        for cpu in self.both:
            cpu.usb[0, TX] = csr
            cpu.pulse(**status)
        self.check(label)
        require(self.factory.control_packets == self.rebuilt.control_packets, "EP0 IN data")

    def install(self, mode):
        for cpu in self.both:
            cpu.write(controller("mode"), "B", mode)
            cpu.write(controller("usb_parts"), "I", cpu.symbols["hid_configure"])
            cpu.write(DEVICE + field("UsbDevice.setup"), "I", cpu.symbols["usb_standard"])

    def setup(self, kind, command, value, index, length, label="EP0 setup"):
        for cpu in self.both:
            cpu.store(cpu.regs[ADDRESS], pack("<BBHHH", kind, command, value, index, length))
        self.pulse(label, 1)

    def reply(self):
        result = bytearray()
        for _ in range(10):
            for packet in self.factory.control_packets:
                result.extend(packet)
            workspace, = self.factory.read(controller("usb"), "I")
            if self.factory.read(workspace + field("UsbWorkspace.device.phase"), "B") == (0,):
                return bytes(result)
            self.pulse("EP0 IN")
        raise AssertionError("Unfinished control transaction")


def test_usb_irq(elf, app):
    pair = IrqPair(elf, app)
    rng = Random(0x1E0210E)
    done, received = field("Controller.usb_tx_done"), field("Controller.usb_rx")
    for source, endpoint in product((done, received), range(1, 5)):
        address = 0x1df0200+source+2*endpoint
        for cpu in pair.both:
            cpu.write(CONTROLLER+source+endpoint*4, "I", address)
            cpu.hook(address, lambda dev, ep, *_, c=cpu, s=source: c.events.append((s, dev, ep)))
    for bus, enabled, host, pending in product(range(8), range(8), (0, 1), (0, 1)):
        for cpu in pair.both:
            cpu.write(controller("flags"), "I", (host << 7) | 0x2000)
            cpu.write(controller("disconnect_pending"), "B", pending)
            cpu.write(controller("usb_idle"), "I", 0x1234)
        pair.pulse("USB events", bus=bus, enabled=enabled, tx=rng.getrandbits(16) & ~1,
                   rx=rng.getrandbits(16), tx_mask=rng.getrandbits(16), rx_mask=rng.getrandbits(16))
    for flags, phase, csr in product((0, 2), range(6), range(32)):
        for cpu in pair.both:
            cpu.write(DEVICE, "BBHII", 3, phase, 7, WORK, WORK)
            cpu.write(FLAGS, "B", flags)
            cpu.store(BUFFER, pack("<BBHHH", 0x80, 8, 0, 0, 1))
        pair.pulse("EP0 phases", csr)

    # Bus handling updates the device before EP0 OUT. Data endpoints run last,
    # even when the resume handler has already requested a chip reset.
    def receive(cpu, device, request, *_):
        state, = cpu.read(DEVICE_STATE, "B")
        idle, = cpu.read(controller("usb_idle"), "I")
        cpu.events.append(("EP0", device, request, state, idle))
        return 0

    handler = 0x1DF0A22
    for cpu in pair.both:
        cpu.hook(handler, partial(receive, cpu))
        cpu.write(controller("flags"), "I", 0)
        cpu.write(controller("usb_idle"), "I", 0)
    for bus, state, idle in ((0, 4, 0), (4, 2, 0), (1, 2, 1), (2, 3, 0)):
        for cpu in pair.both:
            cpu.write(DEVICE, "BBHIIIIBBBB", 7, 2, 0, WORK, 0, 0, handler, 4, 0, 0, 0)
        pair.pulse("Simultaneous EP0, TX and RX", 1, bus=bus, tx=3, rx=4)
        expected = [("EP0", DEVICE, REQUEST, state, idle), (done, DEVICE, 1), (received, DEVICE, 2)]
        if bus == 2:
            expected.insert(0, "reset")
        require(pair.factory.events == expected, "USB bus, EP0 and data completion order")

    # A latched completion is still delivered after the port is disabled.
    # EP0 is skipped, but the endpoint callbacks retain the device offset.
    for cpu in pair.both:
        cpu.write(controller("usb"), "I", 0)
    for tx, rx in ((1, 0), (31, 0), (0, 30), (31, 31)):
        pair.pulse("USB completions after disable", 1, tx=tx, rx=rx)
        expected = [(source, DEVICE - WORK, endpoint)
                    for source, mask in ((done, tx), (received, rx))
                    for endpoint in range(1, 5) if mask & (1 << endpoint)]
        require(pair.factory.events == expected, "Device argument after port shutdown")
    return pair.results()


def test_setup(elf, app):
    pair = IrqPair(elf, app)

    def setup(state, kind, command, value, index, length):
        for cpu in pair.both:
            cpu.write(DEVICE, "BBH", 5, 0, 0)
            cpu.write(DEVICE_STATE, "4B", state, 0, 0, 0)
        try:
            pair.setup(kind, command, value, index, length)
        except AssertionError as error:
            raise AssertionError(f"{state=} {kind=:x} {command=:x} {value=:x} "
                                 f"{index=} {length=}") from error

    for state, command, value, length in product((2, 3, 4), range(11), (0, 1, 2, 128),
                                                 (0, 1, 8)):
        setup(state, 0, command, value, 0, length)
    for state, cmd, index, feature in product((2, 3, 4), range(5), (0, 1, 2, 0x81), range(2)):
        setup(state, 2, cmd, feature, index, 2)
    for mode, value, length in product((10, 11, 12, 18),
            (0, 0x100, 0x200, 0x300, 0x301, 0x302, 0x303, 0x304, 0x3ee, 0x400), (0, 1, 8, 64, 255)):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", mode)
        setup(3, 0x80, 6, value, 0, length)
    for kind, index in product((1, 0x81, 0x83, 0x1f), (0, 1, 4, 5, 255)):
        setup(4, kind, 6, 0x2200, index, 0x200)
    for address in (0, 1, 127, 128, 255):
        for cpu in pair.both:
            cpu.next_address = address
        setup(3, 0, 5, 7, 0, 0)
        require(pair.factory.next_address is None, "SET_ADDRESS set the deferred flag")
        require(pair.factory.read(DEVICE, "B") == (address,), "Resample deferred address")

    # The immediate path retains the original address across the stall
    # handshake even if another transfer replaces the device field.
    for index, length, replacement in product((0, 1), (0, 1), (1, 85, 127)):
        if not index and not length:
            continue
        for cpu in pair.both:
            cpu.pending_address = replacement
        setup(3, 0, 5, 17, index, length)
        for cpu in pair.both:
            require(cpu.pending_address is None, "Stall in the address-pending phase")
            require(cpu.usb[0] == 17, "Address retained during the status handshake")
            require(cpu.read(DEVICE, "B") == (0,), "Clear address field after the stall")

    # A nonzero filter result consumes SET_ADDRESS. The handler's full
    # return word matters even when its low byte is zero.
    def consume(cpu, device, request, *_):
        require(cpu.read(request, "BBH") == (0, 5, 17), "Address request at the filter")
        cpu.write(device, "2B", selected_address, 4)
        return handled

    for cpu in pair.both:
        cpu.write(DEVICE + field("UsbDevice.setup"), "I", 0x1DF0A42)
        cpu.hook(0x1DF0A42, lambda *args, cpu=cpu: consume(cpu, *args))

    for handled, selected_address in ((1, 31), (0x100, 63)):
        setup(3, 0, 5, 17, 0, 0)
        for cpu in pair.both:
            require(cpu.usb[0] == selected_address and cpu.read(DEVICE, "B") == (0,),
                    "Filtered address")
            require(not cpu.read(FLAGS, "B")[0] & 2, "Skip the generic address handler")

    # A filter can change phase and still ask the generic handler to
    # run. Invalid requests can either leave that phase alone or stall.
    def defer(cpu, device, *_):
        require(cpu.read(device + 1, "B") == (3,), "Initial stall phase")
        cpu.write(device + 1, "B", phase)
        return 0

    for cpu in pair.both:
        cpu.write(DEVICE + field("UsbDevice.setup"), "I", 0x1DF0A40)
        cpu.hook(0x1DF0A40, lambda *args, cpu=cpu: defer(cpu, *args))

    for phase, state in product((0, 2), range(1, 6)):
        for command, value in product((1, 3, 9), (0, 1, 2)):
            setup(state, 0, command, value, 0, 0)
        for command, value in ((0, 0), (5, 7), (5, 128), (6, 0x304), (6, 0x500), (8, 0)):
            setup(state, 0, command, value, 0, 2 if command != 5 else 0)
        setup(state, 0, 9, 1, 1, 0)
        setup(state, 0, 9, 1, 0, 1)
        for command, endpoint, feature in product((0, 1, 3), (0, 1, 0x81), (0, 1)):
            setup(state, 2, command, feature, endpoint, 2)

    for phase in (0, 1, 2, 3, 0x100, 0x102):
        for cpu in pair.both:
            cpu.write(PHASE, "B", 2)
            address = 0x1df00e0+phase*2
            cpu.write(DEVICE + field("UsbDevice.receive"), "I", address)
            cpu.hook(address, lambda *_, result=phase: result)
        pair.pulse("EP0 OUT", 1)
        expected = address if phase == 2 else 0
        require(pair.factory.read(DEVICE + field("UsbDevice.receive"), "I") == (expected,),
                "Full OUT callback result")
        require(pair.factory.read(PHASE, "B") == (phase & 255,), "Byte-sized EP0 phase")

    check_workspace(pair)
    return pair.results()


def check_workspace(pair):
    """The IRQ keeps its device while setup callbacks can replace the request area."""
    other = WORK + 1024
    request_area = other + field("UsbWorkspace.request")
    other_state = other + field("UsbWorkspace.device.state")
    setup, handler = 0x1DF0A20, 0x1DF0A22
    pair.windows = (*pair.windows, (other, size("UsbWorkspace")))

    def reset(phase=0, flags=0):
        for cpu in pair.both:
            cpu.write(controller("usb"), "I", WORK)
            cpu.store(WORK, bytes(size("UsbWorkspace")))
            cpu.store(other, bytes(size("UsbWorkspace")))
            cpu.write(DEVICE, "BBHIIIIBBBB", 7, phase, 0, WORK, 0, setup, handler, 4, 0, flags, 0)
            cpu.write(other_state, "B", 4)

    def redirect(cpu, device, request, *_):
        cpu.events.append(("setup", device, request))
        cpu.write(controller("usb"), "I", other)
        return 0

    def receive(cpu, device, request, *_):
        cpu.events.append(("receive", device, request))
        return 0

    for cpu in pair.both:
        cpu.hook(setup, lambda *args, cpu=cpu: redirect(cpu, *args))
        cpu.hook(handler, lambda *args, cpu=cpu: receive(cpu, *args))

    # A zero return selects the standard handler for the original recipient.
    for kind, command, index, expected in ((0x80, 8, 0, b"\x01"), (0x82, 0, 2, bytes(2))):
        reset()
        for cpu in pair.both:
            cpu.write(request_area, "BBHHH", 0xff, command, 0, index, len(expected))
        pair.setup(kind, 0xff, 0, 0, 0, "Workspace after setup callback")
        require(pair.factory.events == [("setup", DEVICE, REQUEST)], "Original setup request")
        require(pair.factory.control_packets == [expected], "Replacement setup request")

    # GET_CONFIGURATION observes the IRQ device. SET_CONFIGURATION uses
    # the selected port for both its state check and its transition.
    for initial, active in product((2, 3, 4), repeat=2):
        reset()
        for cpu in pair.both:
            cpu.write(DEVICE_STATE, "B", initial)
            cpu.write(other_state, "B", active)
            cpu.write(request_area, "BBHHH", 0x80, 8, 0, 0, 1)
        pair.setup(0x80, 8, 0, 0, 1, "Read configuration after port change")
        packets = [] if initial == 2 else [bytes([initial == 4])]
        require(pair.factory.control_packets == packets, "Read IRQ device state")
        for value in (0, 1, 2):
            reset()
            for cpu in pair.both:
                cpu.write(DEVICE_STATE, "B", initial)
                cpu.write(other_state, "B", active)
                cpu.write(request_area, "BBHHH", 0, 9, value, 0, 0)
            pair.setup(0, 9, value, 0, 0, "Set configuration after port change")
            expected = active if active == 2 or value > 1 else 3 + value
            require(pair.factory.read(DEVICE_STATE, "B") == (initial,), "Preserve IRQ device state")
            require(pair.factory.read(other_state, "B") == (expected,), "Configure selected port")

    for index in range(5):
        reset()
        for cpu in pair.both:
            cpu.write(request_area, "BBHHH", 0, 0, 0, index, 0)
            cpu.write(other + field("UsbWorkspace.handlers") + index * 4, "I", handler)
        pair.setup(1, 0xff, 0, 255, 0, "Workspace for interface callback")
        require(pair.factory.events[-1] == ("receive", DEVICE, request_area), "Interface workspace")

    def copy_request(cpu, dst, src, length, unused):
        result = cpu.copy(dst, src, length, unused)
        if dst == REQUEST and length == size("UsbRequest"):
            cpu.write(controller("usb"), "I", other)
        return result

    reset()
    for cpu in pair.both:
        cpu.hook(MEMCPY, lambda *args, cpu=cpu: copy_request(cpu, *args))
        cpu.write(request_area, "BBHHH", 0x80, 8, 0, 0, 1)
    pair.setup(0x1f, 0xff, 0, 0, 0, "Workspace after EP0 read")
    require(pair.factory.events[0] == ("setup", DEVICE, request_area), "Fresh request after read")
    require(pair.factory.control_packets == [b"\x01"], "Updated recipient after EP0 read")
    for cpu in pair.both:
        cpu.hook(MEMCPY, cpu.copy)

    def change_port(cpu, *_):
        cpu.write(controller("usb"), "I", other)
        return 0

    reset(flags=2)
    for cpu in pair.both:
        cpu.hook("usb_read_power",
                 lambda *args, cpu=cpu: change_port(cpu, *args))
    pair.pulse("Workspace on deferred address", 0, bus=4)
    require(pair.factory.read(DEVICE_STATE, "B") == (2,), "Reset state on original port")
    require(pair.factory.read(other_state, "B") == (3,), "Address on selected port")

    reset(phase=2)
    pair.pulse("Workspace for EP0 OUT", 1, bus=4)
    require(pair.factory.events == [("receive", DEVICE, request_area)], "OUT request workspace")


def check_hid_dma(cpu):
    # Compare the actual registers with this image's buffers. A stale factory
    # address can point outside the linked objects and have no translation.
    require(cpu.regs[ADDRESS+4] == cpu.at(TX_DMA) and cpu.regs[ADDRESS+16] == cpu.at(RX_DMA),
            "EP1 IN and EP2 OUT DMA buffers")


def test_enumeration(elf, app):
    counts, coverage = None, set()
    for mode, vendor, product_id in ((10, 0x45e, 0x028e), (11, 0x57e, 0x2009),
                                     (12, 0x57e, 0x2009), (18, 0x57e, 0x2009)):
        pair = IrqPair(elf, app)
        pair.install(mode)
        pair.pulse("USB reset", bus=4, tx=0)
        pair.setup(0x80, 6, 0x100, 0, 18)
        device = pair.reply()
        require(len(device) == 18 and device[8:12] == pack("<HH", vendor, product_id), "VID/PID")
        pair.setup(0, 5, 17, 0, 0)
        pair.pulse("Set address status")
        require(pair.factory.usb[0] == 17, "Device address")
        pair.setup(0x80, 6, 0x200, 0, 9)
        header = pair.reply()
        length = int.from_bytes(header[2:4], "little")
        pair.setup(0x80, 6, 0x200, 0, length)
        config = pair.reply()
        require(len(config) == length and config[:9] == header, "Configuration length")
        pair.setup(0x80, 6, 0x302, 0x409, 255)
        name = pair.reply()[2:].decode("utf-16le")
        require(name == ("XBOX 360 For Windows" if mode == 10 else "Pro Controller"), "Product")
        pair.setup(0, 9, 1, 0, 0)
        require(pair.factory.read(DEVICE_STATE, "B") == (4,), "USB configured")
        pair.setup(0x81, 6, 0x2200, 0, 255)
        require(len(pair.reply()) == (120 if mode == 10 else 203), "HID report descriptor")
        pair.setup(0x21, 9, 0x201, 0, 8)
        for cpu in pair.both:
            cpu.store(BUFFER, bytes([0, 0, 1, 0, 121, 0, 0, 0]))
        pair.pulse("HID control OUT", 1)
        require(pair.factory.read(controller("motors"), "BB") == (121, 255), "Control rumble")
        for cpu in pair.both:
            check_hid_dma(cpu)
            aux = cpu.symbols["usb_aux_tx"] if mode == 12 else 0
            require(cpu.regs[ADDRESS+12] == aux, "EP2 IN DMA only in composite mode")
            cpu.store(RX_DMA, bytes(range(64)))
            cpu.usb.update({(2, 20): 1, (2, 22): 64, (2, 23): 0})
        pair.pulse("HID interrupt OUT", tx=0, rx=4)
        require(pair.factory.load(controller("hid_mailbox"), 64) == bytes(range(64)), "USB inbox")
        extra, visited = pair.results()
        counts = extra if counts is None else counts + extra
        coverage.update(visited)
    return counts, coverage


def test_port(elf, app):
    pair = IrqPair(elf, app, install=False)
    initial = pair.windows
    for mode, classes in product((10, 11, 12, 18), (8, 1, 9)):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", mode)
            cpu.write(controller("usb_parts"), "5I", *([0]*5))
        for _ in range(2):
            pair.call("usb_mode", 0, classes, budget=60000)
            allocation, = pair.factory.read(controller("usb_port_state"), "I")
            require(allocation and pair.factory.read(controller("usb"), "I") ==
                    (allocation + field("UsbAllocation.workspace"),), "Shared USB port state")
            pair.windows = (*initial, (allocation, size("UsbAllocation")))
            pair.check("USB allocation")
            for cpu in pair.both:
                require(cpu.read(VECTORS+4*IRQ, "I") == (cpu.symbols["usb0_g_isr"],),
                        "Registered USB IRQ")
                require(cpu.regs[ADDRESS] == cpu.symbols["control_dma"], "Control DMA")
        pair.pulse("USB port reset", bus=4, tx=0)
        pair.setup(0x80, 6, 0x200, 0, 512)
        config = pair.reply()
        length = 9 + (23 if classes & 1 else 0)
        if classes & 8:
            length += 130 if mode == 10 else 32
        require(len(config) == length, "Port configuration size")
        if classes & 1:
            pair.setup(0xa1, 254, 0, 0, 1)
            require(pair.reply() == bytes(1), "Mass storage LUN")
        pair.windows = initial
        pair.call("usb_mode", 0, 0, budget=60000)
        for pointer in ("mass", "usb_port_state", "endpoints", "usb"):
            require(pair.factory.read(controller(pointer), "I") == (0,), "USB port release")
        # The whole heap apart from its first block header is free again.
        require(pair.factory.read(at("heap_available"), "I") == (0x20ff8,), "USB heap leak")

    # Switching from both classes to HID reuses the second builder slot.
    for classes in (9, 8):
        pair.call("usb_mode", 0, classes, budget=60000)
    pair.setup(0x80, 6, 0x200, 0, 512)
    require(len(pair.reply()) == 9 + 2*32, "Reused USB configuration slots")
    pair.call("usb_mode", 0, 0, budget=60000)

    for cpu in pair.both:
        cpu.hook("zalloc", lambda *_: 0)
    pair.call("usb_mode", 0, 8, budget=60000)
    require(pair.factory.read(controller("usb"), "I") == (0,), "USB allocation failure")
    pair.call("usb_mode", 0, 0, budget=60000)

    verify_port_buffers(pair)
    return pair.results()


def verify_port_buffers(pair):
    # A preemption during either ROM fill can replace the published USB
    # storage. The endpoint table and EP0 state each have their own owner.
    first, second, control = 0x19000, 0x19400, 0x19800
    endpoints, workspace_offset = size("UsbEndpoints"), field("UsbAllocation.workspace")
    whole = size("UsbAllocation")
    pair.windows += ((first, whole), (second, whole), (control, size("UsbWorkspace")))
    for cpu in pair.both:
        def allocate(length, *_, c=cpu):
            c.events.append(("allocate", length))
            c.store(first, bytes(length))
            return first

        def release(ptr, *_, c=cpu):
            # Both consumers have been detached, but the slot is still live.
            c.events.append(("free", ptr, c.read(controller("usb_port_state"), "I")[0],
                             c.read(controller("endpoints"), "I")[0],
                             c.read(controller("usb"), "I")[0]))

        def fill(dst, value, length, extra, c=cpu):
            result = c.fill(dst, value, length, extra)
            if length == endpoints:
                require(c.read(controller("usb_port_state"), "I") == (dst,) and
                        c.read(controller("endpoints"), "I") == (dst,),
                        "Endpoint owner before clear")
                c.write(controller("usb_port_state"), "I", allocation)
            elif length == size("UsbWorkspace"):
                require(c.read(controller("usb"), "I") == (dst,), "EP0 owner before clear")
                c.write(controller("usb"), "I", workspace)
            c.events.append(("clear", c.origin(dst), length))
            return result

        def configure(port, output, *_, c=cpu):
            c.events.append(("configure", port, output))
            return 0

        cpu.hook("zalloc", allocate)
        cpu.hook("free", release)
        cpu.hook(MEMSET, fill)
        cpu.hook("usb_configuration", configure)

    for reuse, allocation, replace_control in product((False, True), (first, second),
                                                       (False, True)):
        workspace = control if replace_control else allocation + workspace_offset
        for cpu in pair.both:
            cpu.store(first, bytes([0xa5])*whole)
            cpu.store(second, bytes([0x5a])*whole)
            cpu.store(control, bytes(size("UsbWorkspace")))
            cpu.write(controller("usb_port_state"), "I", first if reuse else 0)
        pair.call("usb_mode", 0, 8, budget=60000)
        expected = [("clear", controller("usb_rx"), 20), ("clear", controller("usb_tx_done"), 20),
                    ("clear", first, endpoints),
                    ("clear", allocation + workspace_offset, size("UsbWorkspace")),
                    ("configure", 0, workspace)]
        if not reuse:
            expected.insert(2, ("allocate", whole))
        require(pair.factory.events == expected, "USB port initialization order")
        require(pair.factory.read(controller("endpoints"), "I") == (first,),
                "Published endpoint storage")
        device = workspace + field("UsbWorkspace.device")
        require(pair.factory.read(device + field("UsbDevice.buffer"), "I") == (workspace,) and
                pair.factory.read(device + field("UsbDevice.state"), "B") == (2,),
                "EP0 initialization after preemption")
        # The test allocator keeps the EP0 buffer after unbinding. Its setup
        # pointer still names the standard handler, even with controller.usb null.
        pair.call("usb_mode", 0, 0, budget=60000)
        for cpu in pair.both:
            require(cpu.read(device + field("UsbDevice.setup"), "I") ==
                    (cpu.symbols["usb_standard"],),
                    "Detached EP0 setup callback")
        require(pair.factory.events == [("delay", 15), ("free", allocation, allocation, 0, 0)],
                "Release current allocation after unbinding both consumers")
        require(pair.factory.read(controller("usb_port_state"), "I") == (0,),
                "Released USB storage")
