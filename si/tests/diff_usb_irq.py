"""Drive the real USB IRQ through EP0 setup, data, status and bus events."""

from itertools import product
from random import Random
from struct import pack

from board import CONTROLLER
from diff_endpoint import BUFFER, COUNT, STATE, TX, Endpoint
from diff_usb import UsbCallbacks
from machine import VECTORS, require
from usb import COMMAND, DEVICE, INDEX, READ, WORK

IRQ = 9
RX_DMA = 0x11b08


class UsbIrq(Endpoint):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.write(CONTROLLER+384, "I", STATE)
        self.write(STATE, "I", BUFFER)
        self.control_packets = []
        self.write(DEVICE+4, "I", WORK)
        self.write(DEVICE+20, "B", 2)
        self.write(VECTORS+IRQ*4, "I", self.symbols.get("usb_irq", 0x1E0210E))
        self.cpu.irq_config(IRQ, 1, 3)
        self.hook(self.symbols.get("p33_reset", 0x198), lambda *_: self.events.append("reset"))
        self.hook(self.symbols.get("task_delay", 0x1908),
                  lambda ticks, *_: self.events.append(("delay", ticks)))
        self.hook(self.symbols.get("bluetooth_disconnect", 0x1E01D38),
                  lambda *_: self.events.append("disconnect"))

    def mmio(self, address, width, write, value):
        if write and address == COUNT:
            self.control_packets.append(self.load(BUFFER, value))
        if not write and address == COMMAND and self.pending and self.pending & READ:
            if self.pending >> 8 & 63 == TX and self.usb.get(INDEX) == 0:
                if self.usb.get((0, TX)) == 0x60:
                    self.usb[0, TX] = 4
        return super().mmio(address, width, write, value)

    def pulse(self, bus=0, tx=1, rx=0, enabled=7, tx_mask=31, rx_mask=31):
        for reg, word in ((2, tx), (4, rx), (7, tx_mask), (9, rx_mask)):
            self.usb[reg], self.usb[reg+1] = word & 255, word >> 8
        self.usb.update({6: bus, 11: enabled})
        self.events.clear()
        self.control_packets.clear()
        self.interrupt(IRQ, budget=40000)


class IrqPair(UsbCallbacks):
    def __init__(self, elf, app):
        super().__init__(elf, app, ((CONTROLLER, 6712), (STATE, 1024), (RX_DMA, 68)), UsbIrq)

    def pulse(self, label, csr=0, **status):
        for cpu in self.both:
            cpu.usb[0, TX] = csr
            cpu.pulse(**status)
        self.check(label)
        require(self.factory.control_packets == self.rebuilt.control_packets, "EP0 IN data")

    def install(self, mode):
        for cpu in self.both:
            cpu.write(CONTROLLER+92, "B", mode)
            cpu.write(CONTROLLER+880, "I", cpu.symbols.get("hid_configure", 0x1E003D2))
            cpu.write(DEVICE+12, "I", cpu.symbols.get("usb_standard", 0x1E01D6A))

    def setup(self, kind, command, value, index, length, label="EP0 setup"):
        for cpu in self.both:
            cpu.store(BUFFER, pack("<BBHHH", kind, command, value, index, length))
        self.pulse(label, 1)

    def reply(self):
        result = bytearray()
        for _ in range(10):
            for packet in self.factory.control_packets:
                result.extend(packet)
            if self.factory.read(DEVICE+1, "B") == (0,):
                return bytes(result)
            self.pulse("EP0 IN")
        raise AssertionError("Unfinished control transaction")


def compare(elf, app):
    pair = IrqPair(elf, app)
    rng = Random(0x1E0210E)
    for source, endpoint in product((840, 860), range(1, 5)):
        address = 0x1df0200+source+2*endpoint
        for cpu in pair.both:
            cpu.write(CONTROLLER+source+endpoint*4, "I", address)
            cpu.hook(address, lambda dev, ep, *_, c=cpu, s=source: c.events.append((s, dev, ep)))
    for bus, enabled, host, pending in product(range(8), range(8), (0, 1), (0, 1)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+328, "I", (host << 7) | 0x2000)
            cpu.write(CONTROLLER+440, "B", pending)
            cpu.write(CONTROLLER+236, "I", 0x1234)
        pair.pulse("USB events", bus=bus, enabled=enabled, tx=rng.getrandbits(16) & ~1,
                   rx=rng.getrandbits(16), tx_mask=rng.getrandbits(16), rx_mask=rng.getrandbits(16))
    for flags, phase, csr in product((0, 2), range(6), range(32)):
        for cpu in pair.both:
            cpu.write(DEVICE, "BBHII", 3, phase, 7, WORK, WORK)
            cpu.write(DEVICE+22, "B", flags)
            cpu.store(BUFFER, pack("<BBHHH", 0x80, 8, 0, 0, 1))
        pair.pulse("EP0 phases", csr)
    return pair.results()


def compare_setup(elf, app):
    pair = IrqPair(elf, app)

    def setup(state, kind, command, value, index, length):
        for cpu in pair.both:
            cpu.write(DEVICE, "BBH", 5, 0, 0)
            cpu.write(DEVICE+20, "4B", state, 0, 0, 0)
        try:
            pair.setup(kind, command, value, index, length)
        except AssertionError as error:
            raise AssertionError(f"{state=} {kind=:x} {command=:x} {value=:x} {index=} {length=}") from error

    for state, command, value, length in product((2, 3, 4), range(11), (0, 1, 2, 128), (0, 1, 8)):
        setup(state, 0, command, value, 0, length)
    for state, cmd, index, feature in product((2, 3, 4), range(5), (0, 1, 2, 0x81), range(2)):
        setup(state, 2, cmd, feature, index, 2)
    for mode, value, length in product((10, 11, 12, 18),
            (0, 0x100, 0x200, 0x300, 0x301, 0x302, 0x303, 0x304, 0x3ee, 0x400), (0, 1, 8, 64, 255)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+92, "B", mode)
        setup(3, 0x80, 6, value, 0, length)
    for kind, index in product((1, 0x81, 0x83, 0x1f), (0, 1, 4, 5, 255)):
        setup(4, kind, 6, 0x2200, index, 0x200)
    for phase in (0, 1, 2, 3):
        for cpu in pair.both:
            cpu.write(DEVICE+1, "B", 2)
            address = 0x1df00e0+phase*2
            cpu.write(DEVICE+16, "I", address)
            cpu.hook(address, lambda *_, result=phase: result)
        pair.pulse("EP0 OUT", 1)
    return pair.results()


def compare_enumeration(elf, app):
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
        size = int.from_bytes(header[2:4], "little")
        pair.setup(0x80, 6, 0x200, 0, size)
        config = pair.reply()
        require(len(config) == size and config[:9] == header, "Configuration length")
        pair.setup(0x80, 6, 0x302, 0x409, 255)
        name = pair.reply()[2:].decode("utf-16le")
        require(name == ("XBOX 360 For Windows" if mode == 10 else "Pro Controller"), "Product")
        pair.setup(0, 9, 1, 0, 0)
        require(pair.factory.read(DEVICE+20, "B") == (4,), "USB configured")
        pair.setup(0x81, 6, 0x2200, 0, 255)
        require(len(pair.reply()) == (120 if mode == 10 else 203), "HID report descriptor")
        pair.setup(0x21, 9, 0x201, 0, 8)
        for cpu in pair.both:
            cpu.store(BUFFER, bytes([0, 0, 1, 0, 121, 0, 0, 0]))
        pair.pulse("HID control OUT", 1)
        require(pair.factory.read(CONTROLLER+58, "BB") == (121, 255), "Control rumble")
        for cpu in pair.both:
            cpu.store(RX_DMA, bytes(range(64)))
            cpu.usb.update({(2, 20): 1, (2, 22): 64, (2, 23): 0})
        pair.pulse("HID interrupt OUT", tx=0, rx=4)
        require(pair.factory.load(CONTROLLER+2732, 64) == bytes(range(64)), "USB inbox")
        extra, visited = pair.results()
        counts = extra if counts is None else counts + extra
        coverage.update(visited)
    return counts, coverage
