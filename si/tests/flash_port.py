"""Exercise the RAM-resident NOR driver below the flash controller."""

from addresses import at
from flash import CACHE, SFC
from machine import require
from nor import LIMIT, Nor

TAGS = 0xFC000
CLOCK = at("nor_clock")
ACTIVE = at("nor_active")
TICKS = 0x10F0F0
HZ = 96000000


class FlashPort(Nor):
    def __init__(self, **kwargs):
        super().__init__(mock_port=False, **kwargs)
        self.cpu.map(TAGS, 2048)
        self.regs.update({CACHE: 0x3720, SFC: 1, TICKS: 0, TICKS + 4: HZ//100})
        self.write(at("system_rate"), "III", HZ, HZ//2, HZ//4)
        self.hook(0x1127D4, self.suspend)
        self.hook(0x1127D8, self.resume_sfc)

    def suspend(self, mode, *_):
        require(mode == 1 and self.regs[SFC] & 1, "SFC already off")
        require(self.read(ACTIVE, "B") == (1,), "NOR port not active")
        self.regs[SFC] &= ~1
        self.events.append(("suspend",))

    def resume_sfc(self, mode, *_):
        require(mode == 1 and not self.regs[SFC] & 1, "SFC already on")
        self.regs[SFC] |= 1
        self.events.append(("resume",))

    def run(self, count):
        if self.regs.get(SFC, 1) & 1:
            return super().run(count)
        trace = self.cpu.run_raw_trace(count)
        n, rows = trace
        for pc in rows[:n * 20:20]:
            require((pc & 0x1FFFFFF) < 0x30000, f"Flash access with SFC off at {pc:#x}")
        return self.record(trace)

    def mmio(self, address, width, write, value):
        if address == TICKS and not write:
            self.regs[TICKS] = (self.regs[TICKS] + 32) % (self.regs[TICKS + 4] + 32)
        return super().mmio(address, width, write, value)

    def seed_cache(self, page):
        # Four consecutive pages in every set. Include non-tag flag bits.
        self.write(TAGS, "512I", *[0xC0000000 | (page + i % 4) for i in range(512)])


SPI = 0x1E1C00
PINS = 0x1E50C0
SELECT = 8
READ, ACK, DONE = 0x1000, 0x4000, 0x8000


class SpiFlash(FlashPort):
    """Drive the actual SPI0 register interface, one CS interval at a time."""

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs.update({PINS: 0xFF, PINS + 8: 0xFFFF, SPI: 1, SPI + 8: 0,
                          SPI + 12: 0, SPI + 16: 0})
        self.selected_bytes = None
        self.polls = 0
        self.responses = None
        self.write_enabled = False
        self.cycles = []

    def exchange(self, byte):
        require(self.selected_bytes is not None, "Clock without chip select")
        control = self.regs[SPI]
        lanes = 1 << ((control >> 10) & 3)
        receive = bool(control & READ)
        if receive:
            require(byte == 255, "Missing read strobe")
            if self.responses is None:
                require(self.selected_bytes == [(1, False, 5)], "Unspecified input on SPI0")
                byte = 0
            else:
                byte = next(self.responses)
        self.selected_bytes.append((lanes, receive, byte))
        self.polls = 2
        return byte

    def apply(self):
        """Apply program and erase commands when the chip is deselected."""
        if any(read or lanes != 1 for lanes, read, _ in self.selected_bytes):
            return
        opcode, *data = (b for _, _, b in self.selected_bytes)
        if opcode == 6:
            self.write_enabled = True
            return
        sizes = {0x20: 4096, 0x81: 256, 0xD8: 65536}
        if opcode not in sizes and opcode != 2:
            return
        require(self.write_enabled, "NOR write missing WREN")
        self.write_enabled = False
        offset = int.from_bytes(data[:3], "big")
        require(self.physical_base <= offset < LIMIT, "Unexpected flash offset")
        address = self.mapped_address(offset)
        if opcode == 2:
            payload = data[3:]
            require((offset & 255) + len(payload) <= 256, "SPI0 crossed a page")
            old = self.load(address, len(payload))
            self.store(address, bytes(a & b for a, b in zip(old, payload)))
        else:
            size = sizes[opcode]
            require(len(data) == 3 and not offset % size, "Unaligned erase")
            self.store(address, b"\xff"*size)

    def mmio(self, address, width, write, value):
        if address not in (PINS, PINS + 8, SPI, SPI + 8, SPI + 12, SPI + 16):
            return super().mmio(address, width, write, value)
        require(width == 4 and not self.regs[SFC] & 1, "Unexpected SPI0 access")
        if write:
            self.writes.append((address, value))
            if address == PINS:
                require(not self.regs[PINS + 8] & SELECT, "Select still an input")
                if value & SELECT:
                    require(self.selected_bytes is not None, "Unbalanced CS")
                    require(not self.polls and not self.regs[SPI] & DONE,
                            "CS released before SPI0 completion and acknowledgement")
                    self.apply()
                    self.events.append(("SPI0", self.selected_bytes))
                    self.selected_bytes = None
                else:
                    require(self.selected_bytes is None, "Nested CS")
                    self.selected_bytes = []
            elif address == SPI and value & ACK:
                require(self.regs[SPI] & DONE, "Early SPI acknowledgement")
                value &= ~(DONE | ACK)
            elif address == SPI + 8:
                value = self.exchange(value)
            elif address == SPI + 16:
                for byte in self.load(self.regs[SPI + 12], value):
                    self.exchange(byte)
            self.regs[address] = value
        elif address == SPI and self.polls:
            self.polls -= 1
            if not self.polls:
                self.regs[address] |= DONE
        self.cycles.append((address, write, self.regs[address]))
        return self.regs[address]
