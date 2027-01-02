"""Exercise the BR23 endpoint banks, transfer completion and timeouts."""

from itertools import product
from random import Random
from struct import pack, pack_into

from addresses import field, size
from board import CONTROLLER, controller
from context import JIFFIES
from machine import Machine, require
from test_diff_usb import UsbPair
from usb import ADDRESS, COMMAND, COUNT, INDEX, READ, Usb

STATE, BUFFER, DATA = 0x18100, 0x18200, 0x18400
TX, RX = 17, 20
# The bank of a bulk endpoint holds one packet, up to a spare word.
BANK = 68
# The Controller up to the state of the Switch.
STATE_SIZE = controller("switch_user") - CONTROLLER


class Endpoint(Usb):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.packets = []
        self.advance = False
        self.auto_ack = False

    def mmio(self, address, width, write, value):
        if write and address == COUNT+4:
            self.packets.append(self.load(self.regs[ADDRESS+4], value))
        if not write and address == COMMAND and self.pending is not None and not self.delay:
            reg = self.pending >> 8 & 63
            endpoint = self.usb.get(INDEX, 0)
            if self.pending & READ:
                if reg in (TX, RX) and self.advance:
                    now, = self.read(JIFFIES, "I")
                    self.write(JIFFIES, "I", (now+1) & 0xffffffff)
                if reg == RX and self.usb.get((endpoint, RX), 0) & 0x10:
                    # The FIFO flush consumes this completion, including
                    # short reads that return to poll RXCSR once more.
                    self.usb[endpoint, RX] &= ~1
                # EP0 uses bit zero for RXPKTRDY. Only interrupt and
                # bulk transmit banks may complete a pending IN packet here.
                if reg == TX and endpoint and self.auto_ack:
                    self.usb[endpoint, TX] &= ~1
        return super().mmio(address, width, write, value)


def test_endpoint(elf, app):
    pair = UsbPair(elf, app, ((controller("endpoints"), 4), (STATE, 1024), (JIFFIES, 4)), Endpoint)
    rng = Random(0x1E00C7E)
    for cpu in pair.both:
        cpu.store(DATA, bytes(range(256)))
    for present in (False, True):
        for cpu in pair.both:
            cpu.write(controller("endpoints"), "I", STATE if present else 0)
        pair.call("usb_set_dma_raddr", 0, 0, BUFFER)
        pair.call_port("usb_get_dma_raddr", 0, result=True)
        # EP0 always uses the shared control address. The data endpoint
        # sizes, and the OUT bank when selected, reach the last word of
        # the preceding table.
        for direction, kind, irq in product((0, 128), range(4), (0, 1)):
            for cpu in pair.both:
                cpu.store(STATE, bytes([0xa5]) * size("UsbEndpoints"))
            pair.open_endpoint(direction, kind, irq, BUFFER)
            if not present:
                table = pair.factory.load(STATE, size("UsbEndpoints"))
                require(table == bytes([0xa5]) * size("UsbEndpoints"), "Inactive EP0")
                continue
            require(pair.factory.regs[ADDRESS] == BUFFER, "Control DMA address")
            require(pair.factory.read(STATE, "I") == (BUFFER,), "Shared control buffer")
            sizes = field("UsbEndpoints.tx_size" if direction else "UsbEndpoints.rx_size")
            require(pair.factory.read(STATE + sizes - 4, "I") == (64,), "Control packet size")
            if not direction:
                bank = BUFFER if kind == 2 else 0
                banks = STATE + field("UsbEndpoints.rx_bank")
                require(pair.factory.read(banks - 4, "I") == (bank,), "EP0 bank selection")
        for cpu in pair.both:
            cpu.store(STATE, bytes(size("UsbEndpoints")))
        for ep, kind, irq, direction in product(range(1, 5), range(1, 4), (0, 1), (0, 128)):
            pair.open_endpoint(ep | direction, kind, irq, BUFFER)
            if direction:
                continue
            for turn in range(3):
                ptr = pair.call_port("usb_get_dma_raddr", ep, result=True)
                expected = BUFFER+BANK if kind == 2 and turn == 1 else BUFFER
                require(ptr == (expected if present else 0), "Alternate bulk DMA banks")
    # The previous DMA address selects a bank. Only an exact match with
    # bank zero selects the first packet, even if DMA was reassigned.
    for ep in range(1, 5):
        pair.open_endpoint(ep, 2, 1, BUFFER)
        for previous in (0, BUFFER + 16, DATA):
            pair.call("usb_set_dma_raddr", 0, ep, previous)
            for expected in (BUFFER + BANK, BUFFER):
                ptr = pair.call_port("usb_get_dma_raddr", ep, result=True)
                require(ptr == expected, "Bulk bank after DMA reassignment")

    for endpoint in (0, 1, 3, 4, 7, 8, 15):
        pair.call_port("usb_set_intr_txe", endpoint)
        pair.call_port("usb_set_intr_rxe", endpoint)
        for disabled in (endpoint, -1):
            pair.call_port("usb_clr_intr_txe", disabled)
            pair.call_port("usb_clr_intr_rxe", disabled)
    for ep, length, bank, wait, discard in product((1, 4), (0, 1, 3, 63, 64),
                                                   (0, 1), (0, 1), (0, 1)):
        pair.open_endpoint(ep, 2, 1, BUFFER)
        if bank:
            pair.call_port("usb_get_dma_raddr", ep, result=True)
        payload = rng.randbytes(length)
        for cpu in pair.both:
            cpu.store(BUFFER+bank*BANK, payload)
            cpu.usb[ep, RX] = 1
            cpu.usb[ep, RX+1] = 0
            cpu.usb[ep, RX+2] = length
            cpu.usb[ep, RX+3] = 0
            cpu.advance = True
        count = pair.call_port("usb_g_ep_read", ep, 0 if discard else DATA, length,
                               wait, result=True)
        require(count == length, "Read length")
        if not discard:
            require(pair.factory.load(DATA, length) == payload, "Received packet")
    for wait in (0, 1):
        for cpu in pair.both:
            cpu.usb[1, RX] = 0
        count = pair.call_port("usb_g_ep_read", 1, DATA, 64, wait, result=True)
        require(count == 0, "No receive packet")

    # A short transfer publishes its bytes in both modes. Only polling
    # returns the partial count when the next FIFO read is empty.
    for wait in (0, 1):
        pair.open_endpoint(1, 3, 1, BUFFER)
        for cpu in pair.both:
            cpu.store(BUFFER, b"short")
            cpu.store(DATA, b"......")
            cpu.write(JIFFIES, "I", 100)
            cpu.usb[1, RX] = 1
            cpu.usb[1, RX+1] = 0
            cpu.usb[1, RX+2] = 5
            cpu.usb[1, RX+3] = 0
            cpu.advance = True
        count = pair.call_port("usb_g_ep_read", 1, DATA, 64, wait, result=True)
        require(count == (0 if wait else 5), "Partial receive timeout")
        require(pair.factory.load(DATA, 6) == b"short.", "Short transfer data")

    pair.open_endpoint(129, 2, 0, BUFFER)
    for length, status, provide in product((0, 1, 63, 64, 65, 128, 155),
                                           (0, 1, 3, 7, 0x4001), (0, 1)):
        payload = rng.randbytes(length)
        for cpu in pair.both:
            cpu.store(DATA, payload)
            cpu.store(BUFFER, bytes(64))
            cpu.advance = status == 1
            cpu.auto_ack = status != 1
            cpu.usb[1, TX] = status & 255
            cpu.usb[1, TX+1] = status >> 8
            cpu.packets.clear()
        sent = pair.call_port("usb_g_ep_write", DATA if provide else 0, length,
                              result=True, budget=24000)
        require(sent == (0 if status == 1 else length), "Send result")
        packets = pair.factory.packets
        require(packets == pair.rebuilt.packets, "Transmit counts and data")
        if status != 1:
            require(b"".join(packets) == (payload if provide else bytes(length)), "USB DMA content")
            require(len(packets) == max(1, (length+63)//64), "USB packet count")
    # The driver uses the configured endpoint limit, even for interfaces
    # advertising a smaller maximum packet size than the DMA stride.
    payload = rng.randbytes(67)
    for capacity in (8, 16, 32):
        for cpu in pair.both:
            cpu.store(DATA, payload)
            cpu.write(STATE + field("UsbEndpoints.tx_size"), "I", capacity)
            cpu.auto_ack = True
            cpu.advance = False
            cpu.usb[1, TX] = cpu.usb[1, TX + 1] = 0
            cpu.packets.clear()
        sent = pair.call_port("usb_g_ep_write", DATA, len(payload), result=True, budget=24000)
        require(sent == len(payload), "Endpoint capacity result")
        packets = [payload[i:i+capacity] for i in range(0, len(payload), capacity)]
        require(pair.factory.packets == pair.rebuilt.packets == packets, "Endpoint capacity")
    pair.open_endpoint(129, 2, 0, BUFFER)
    for now in (0x7ffffffe, 0x7fffffff, 0xfffffffe, 0xffffffff):
        for cpu in pair.both:
            cpu.write(JIFFIES, "I", now)
            cpu.usb[1, TX] = 0
            cpu.usb[1, TX+1] = 0
        sent = pair.call_port("usb_g_ep_write", DATA, 32, result=True)
        require(sent == (0 if now == 0x7fffffff else 32), "Signed deadline comparison")
    for paused, link in product((0, 1, 2), range(256)):
        for cpu in pair.both:
            cpu.write(controller("input_paused_for_update"), "B", paused)
            cpu.write(controller("link_state"), "B", link)
            cpu.packets.clear()
        pair.call("usb_send_report", DATA, 32)
        require(pair.factory.packets == pair.rebuilt.packets, "USB report")
        require(bool(pair.factory.packets) == (paused != 1 and bool(link & 1)), "Link gate")

    # After port release there is no EP1 table. An empty packet still
    # works without a DMA buffer. A busy endpoint still times out.
    for busy in (False, True):
        for cpu in pair.both:
            cpu.write(controller("endpoints"), "I", 0)
            cpu.write(JIFFIES, "I", 0)
            cpu.usb[1, TX], cpu.usb[1, TX + 1] = int(busy), 0
            cpu.auto_ack = False
            cpu.advance = busy
            cpu.packets.clear()
        sent = pair.call_port("usb_g_ep_write", 0, 64 if busy else 0, result=True)
        require(sent == 0, "Released endpoint")
        require(pair.factory.packets == pair.rebuilt.packets == ([] if busy else [b""]),
                "Only the idle endpoint publishes a zero-length packet")
    return pair.results()


class XInputSampling(Machine):
    """Change the input sample as the report bytes reach shared memory."""

    def run(self, count):
        steps = super().run(1)
        if self.snapshot is None:
            work = self.load(controller("report_work"), 20)
            ready = (self.marker in self.cpu.r if self.marker is not None
                     else work[self.offset] != 0xA5)
            if ready:
                self.snapshot = work
                self.write(controller("lt"), "2B", 0x33, 0x44)
                self.write(controller("axes"), "4H", 0x5555, 0x6666, 0x7777, 0x8888)
        return steps

    def capture(self, offset=None, *, axis=None):
        self.offset, self.snapshot = offset, None
        axes = (0x0110, 0x1220, 0x2330, 0x3440)
        self.marker = None if axis is None else axes[axis]
        require(self.marker not in self.cpu.r, "Unambiguous XInput stick sample")
        self.hook(self.symbols["usb_send_report"], lambda *_: None)
        self.store(CONTROLLER, bytes(STATE_SIZE))
        self.write(controller("hat"), "3B", 15, 0x11, 0x22)
        self.write(controller("buttons"), "I", 3 << 16)
        self.write(controller("axes"), "4H", *axes)
        # No byte in the expected packet equals this sentinel.
        self.store(controller("report_work"), b"\xa5"*20)
        self.call(self.symbols["xinput_update"])
        return self.snapshot, self.load(controller("report_current"), 20)


class XInputObserver(Machine):
    """Model a second task acknowledging a change during the report scan."""

    def run(self, count):
        steps = super().run(1)
        flags, = self.read(controller("report_flags"), "I")
        if flags & 0x8000 and self.remaining:
            self.write(controller("report_flags"), "I", flags & ~0x8000)
            self.remaining -= 1
        return steps

    def scan(self, acknowledgments):
        sent = []
        self.hook(self.symbols["usb_send_report"],
                  lambda source, count, *_: sent.append(self.load(source, count)))
        self.store(CONTROLLER, bytes(STATE_SIZE))
        self.store(controller("report_previous"), b"\xff"*20)
        self.remaining = acknowledgments
        self.call(self.symbols["xinput_update"])
        return (self.remaining, self.read(controller("report_flags"), "I")[0],
                self.load(controller("report_previous"), 20), sent)


def test_xinput_ack(elf, app):

    a, b = XInputObserver(app=app), XInputObserver(elf=elf)
    for acknowledgments in range(21):
        expected = a.scan(acknowledgments)
        remaining, flags, previous, sent = expected
        require(remaining == 0, "Missed XInput difference")
        if acknowledgments < 20:
            require(flags == 0x8000 and sent == [previous], "Publish pending change")
        else:
            require(flags == 0 and previous == b"\xff"*20 and not sent, "Last change acknowledged")
        require(b.scan(acknowledgments) == expected, f"XInput acknowledgment {acknowledgments}")

    c, d = XInputSampling(app=app), XInputSampling(elf=elf)
    for offset in range(20):
        snapshot, packet = c.capture(offset)
        left = 0x33 if offset < 4 else 0x11
        right = 0x44 if offset < 5 else 0x22
        expected = pack("<6B4H6x", 0, 20, 0, 12, left, right, 0x8110, 0x9220, 0xA330, 0xB440)
        require(packet == expected, f"XInput sample at {offset}")
        require(snapshot == packet[:offset+1] + b"\xa5"*(19-offset),
                f"XInput byte order at {offset}")
        require(d.capture(offset) == (snapshot, packet), f"Input change at byte {offset}")
    # Right Y is the first read. Replacing all four axes after each
    # sample leaves only the axes at lower indices from the new frame.
    first = (0x8110, 0x9220, 0xA330, 0xB440)
    second = (0xD555, 0xE666, 0xF777, 0x0888)
    for axis in range(4):
        axes = second[:axis] + first[axis:]
        expected = pack("<6B4H6x", 0, 20, 0, 12, 0x33, 0x44, *axes)
        require(c.capture(axis=axis) == d.capture(axis=axis) ==
                (b"\xa5" * 20, expected), f"XInput axis sample {axis}")
    return ({"XInput acknowledgments": 21, "XInput sampling": 20, "XInput axis order": 4},
            a.coverage() | c.coverage())


def test_xinput(elf, app):

    pair = UsbPair(elf, app, ((CONTROLLER, STATE_SIZE), (STATE, 512)), Endpoint)
    rng = Random(0x1E05088)
    for cpu in pair.both:
        cpu.write(controller("endpoints"), "I", STATE)
        cpu.auto_ack = True
    pair.open_endpoint(129, 3, 0, BUFFER)
    for hat, link, paused in product((*range(10), 15, 127, 128, 255), range(4), (0, 1, 2)):
        data = bytearray(rng.randbytes(STATE_SIZE))
        data[field("Controller.hat")] = hat
        data[field("Controller.link_state")] = link
        data[field("Controller.input_paused_for_update")] = paused
        pack_into("<I", data, field("Controller.endpoints"), STATE)
        pack_into("<4H", data, field("Controller.axes"), 0, 32767, 32768, 65535)
        for cpu in pair.both:
            cpu.store(CONTROLLER, data)
            cpu.packets.clear()
        pair.call("xinput_update")
        a, b = pair.both
        require(a.packets == b.packets and len(a.packets) == int(bool(link & 1) and paused != 1),
                "XInput report delivery")
        require(a.read(controller("report_current.xinput.axes"), "4h") == (-32768, -1, 0, 32767),
                "Signed stick range")
        require(a.load(controller("report_previous"), 20) ==
                a.load(controller("report_current"), 20), "History updated")
        for cpu in pair.both:
            cpu.packets.clear()
            cpu.write(controller("link_state"), "B", 1)
            cpu.write(controller("input_paused_for_update"), "B", 0)
        pair.call("xinput_update")
        flags, = a.read(controller("report_flags"), "I")
        require(not a.packets and not b.packets and not flags & 0x8000,
                "Unchanged report stays suppressed when output resumes")
    return pair.results()
