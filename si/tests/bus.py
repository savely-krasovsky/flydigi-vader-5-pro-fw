"""BR23 pin edges and one-byte SPI clocks. All handlers run on the target CPU."""

from board import BOARD, CONTROLLER, PORTS, REPORT, RX, TX, Board
from machine import IRQ_CONTROL, RETURN, VECTORS, require

PORT_IRQ, DMA_IRQ = 13, 15
PORT_HANDLER, DMA_HANDLER = 0x1E0C8D4, 0x1E046A0
CLOCKS = 0x119A4
SPI = 0x1E1D00
LED_SPI = SPI + 0x100
ADDRESS, COUNT = SPI + 12, SPI + 16
RECEIVE, ENABLE_IRQ, CLEAR, PENDING = 0x1000, 0x2000, 0x4000, 0x8000
DIRECTION = 0x1E5088
WAKE, EDGE, ACK, STATUS, MUX = 0x1E5108, 0x1E510C, 0x1E5110, 0x1E5114, 0x1E5120
PHASE = CONTROLLER + 256
REGISTERS = (set(range(0x1E5000, 0x1E5108, 4)) - set(PORTS)
             | {base + offset for base in (SPI - 0x100, SPI, LED_SPI) for offset in range(0, 20, 4)}
             | {0x1E5118, 0x1E511C}
             | set(range(IRQ_CONTROL, IRQ_CONTROL + 32, 4))
             | {WAKE, EDGE, ACK, STATUS, MUX, 0x1E1800, ADDRESS, COUNT})

# The factory inlines initialization into a larger startup routine.
START, READY = 0x1E038D8, 0x1E039BC


class Bus(Board):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs.update(dict.fromkeys(REGISTERS, 0))
        self.io = []
        self.remaining = 0
        self.requests = []
        self.polls = 0
        self.write(CLOCKS, "III", 96000000, 48000000, 24000000)
        if self.tracing:
            self.hook(READY, self.ready)

    def ready(self, *_):
        self.cpu.set_reg("rets", RETURN)

    def start(self):
        if self.tracing:
            self.cpu.set_reg(5, CONTROLLER)
            self.cpu.set_reg(10, BOARD)
            self.cpu.set_reg(11, DIRECTION)
            self.call(START)
        else:
            self.call("bus_start")
        for line, symbol, address in ((PORT_IRQ, "bus_port_irq", PORT_HANDLER),
                                      (DMA_IRQ, "bus_dma_irq", DMA_HANDLER)):
            target, = self.read(VECTORS + 4 * line, "I")
            require(target == self.symbols.get(symbol, address), f"Wrong ISR for IRQ {line}")
            slot = self.regs[IRQ_CONTROL + 4 * (line // 8)] >> (4 * (line % 8))
            require(slot & 15 == 7, f"Wrong enable or priority for IRQ {line}")
        for offset, symbol, address in ((260, "exchange_report", REPORT),
                                        (264, "command_receive", self.dispatch),
                                        (276, "frame_stage", 0x1E03EE6),
                                        (372, "bus_select", 0x1E0413A)):
            require(self.read(CONTROLLER + offset, "I")[0] == self.symbols.get(symbol, address),
                    f"Wrong callback {symbol}")

    def mmio(self, address, width, write, value):
        if address in PORTS and not write and width == 4:
            pin = self.pins[PORTS.index(address)]
            self.io.append(("pin", address, pin))
            return pin
        if address not in REGISTERS or width != 4:
            return super().mmio(address, width, write, value)
        if not write:
            self.io.append(("read", address, self.regs[address]))
            return self.regs[address]
        self.io.append(("write", address, value, self.phase))
        if IRQ_CONTROL <= address < IRQ_CONTROL + 32:
            self.regs[address] = value
            first = 2 * (address - IRQ_CONTROL)
            for index in range(8):
                slot = (value >> (4 * index)) & 15
                self.cpu.irq_config(first + index, slot & 1, slot >> 1)
        elif address == ACK:
            self.regs[STATUS] &= ~value
        elif address in (SPI, LED_SPI):
            if value & CLEAR:
                value &= ~(CLEAR | PENDING)
            if address == SPI and not value & 1:
                self.remaining = 0
            self.regs[address] = value
        else:
            self.regs[address] = value
        if address == COUNT:
            self.remaining = value
            self.io.append(("arm", self.regs[ADDRESS], value,
                            self.cpu.peek(self.regs[ADDRESS], value)))
        return None

    @property
    def phase(self):
        return self.read(PHASE, "I")[0]

    def irq(self, line, pending=True):
        if pending:
            if line == DMA_IRQ:
                self.regs[SPI] |= PENDING
            elif line == PORT_IRQ:
                self.regs[STATUS] |= 1
        self.interrupt(line, budget=80000)

    def select(self, active, read=False):
        if active:
            self.events.clear()
            self.pins[2] &= ~12
            if read:
                self.pins[2] |= 8
                self.polls += 1
        else:
            self.pins[2] |= 4
        require(self.regs[WAKE] & 1 and bool(self.regs[EDGE] & 1) == active,
                f"Chip select edge not armed for active={active}")
        self.irq(PORT_IRQ)

    def clock(self, value):
        control = self.regs[SPI]
        require(control & 1 and control & ENABLE_IRQ and self.remaining > 0,
                "Clock without active SPI DMA")
        require(not self.regs[DIRECTION] & 32, "MISO still an input")
        src = self.regs[ADDRESS] + self.regs[COUNT] - self.remaining
        if control & RECEIVE:
            self.write(src, "B", value)
            result = 0xCC
        else:
            result = self.read(src, "B")[0]
        self.remaining -= 1
        if not self.remaining:
            if control & RECEIVE:
                self.requests.append(self.cpu.peek(RX, 32))
            self.irq(DMA_IRQ)
        return result

    def transaction(self, frame=None):
        self.select(True, read=frame is None)
        if frame is not None:
            for byte in frame:
                self.clock(byte)
        result = bytes(self.clock(0) for _ in range(self.remaining))
        self.select(False)
        require(self.phase == 0 and self.regs[DIRECTION] & 32, "SPI did not release MISO")
        return result

    def state(self):
        # Verify callbacks against the symbols in each ELF before comparing
        # the surrounding bytes with a link that uses different addresses.
        windows = ((BOARD - 8, 124), (RX - 8, 80), (CONTROLLER, 260),
                   (CONTROLLER + 280, 92), (CONTROLLER + 376, 4632))
        return (self.regs.copy(), list(self.io), list(self.events), self.remaining,
                [self.cpu.peek(a, n) for a, n in windows])
