"""Memory and observable service calls of the Main/SI link."""

from machine import require
from memory import Stacks
from p33 import MASK, READ, WRITE

BOARD = 0x2960
RX = 0x6A0C
TX = 0x6A2C
MODE = 0x6D38
CONTROLLER = 0x7310
INPUT = 0x18000
BUFFER = 0x18100
COMPLETE = 0x1DFF000
HCI_SEND = 0x1DFF010
PORTS = (0x1E5004, 0x1E5044, 0x1E5084)
POWER_CONTROL = 0x1E0000
DISPATCH = 0x1E0436E
REPORT = 0x1E03F2A


def packet(command, payload=b""):
    require(len(payload) <= 27, "Payload too long")
    data = bytes([0x5A, 0xA5, command, 32]) + payload.ljust(27, b"\0")
    return data + bytes([sum(data[2:]) & 255])


class Board(Stacks):
    def __init__(self, *, queue_events=False, mock_records=True, mock_delays=True, **kwargs):
        super().__init__(**kwargs)
        self.dispatch = self.symbols.get("command_receive", DISPATCH)
        self.report = self.symbols.get("exchange_report", REPORT)
        if mock_records:
            self.hook(self.symbols.get("records_read", 0x1E29A7E), self.record_read)
            self.hook(self.symbols.get("records_write", 0x1E29B48), self.record_write)
        self.hook(HCI_SEND, self.hci_send)
        self.write(0xE578, "I", HCI_SEND)
        if mock_delays:
            self.hook(self.symbols.get("task_delay", 0x1908),
                      lambda ticks, *_: self.event("delay", ticks))
        self.queue_events = queue_events
        if not queue_events:
            self.hook(self.symbols.get("task_post", 0x259E), self.post)
        self.hook(0x1127F0, lambda state, *_: self.event("boot", state))
        self.hook(COMPLETE, self.complete)
        self.pins = [0xFFFFFFFF] * 3
        self.trigger = 3
        self.reads = None
        self.model_record = bytes(32)
        self.read_size = 32
        self.write_result = None
        self.write(CONTROLLER + 276, "I", 1)

    def event(self, *fields):
        self.events.append(fields)

    def hci_send(self, kind, address, size, _):
        require(size <= 256, "HCI packet size")
        self.event("hci", kind, self.load(address, size))

    def post(self, task, event, arg, value):
        name = self.cpu.peek(task, 12).partition(b"\0")[0]
        self.event("post", name, event, arg, value)

    def record_read(self, key, dst, size, _):
        self.event("read", key, size)
        require(key == 21 and size == 32, "Invalid model read")
        if self.read_size > 0:
            self.cpu.poke(dst, self.model_record[:self.read_size])
        return self.read_size

    def record_write(self, key, src, size, _):
        self.event("write", key, self.cpu.peek(src, size), self.cpu.peek(TX, 32))
        return size if self.write_result is None else self.write_result

    def complete(self, src, size, *_):
        self.event("complete", self.cpu.peek(src, size), self.cpu.peek(BOARD + 60, 32))

    @property
    def trigger(self):
        return self.p33.regs[0x8098]

    @trigger.setter
    def trigger(self, value):
        self.p33.regs[0x8098] = value

    def p33_access(self, op, address, value):
        if op == READ and address == 0x8098:
            self.event("trigger", address)
        elif op == MASK and address == 0xAF:
            self.event("and", address, value)
        elif op == WRITE and address == 0xA0 and value & 16:
            self.event("reset")
        else:
            require(op == READ and address == 0xA0, f"Unexpected P33 access {op, address, value}")

    def mmio(self, address, width, write, value):
        if width == 4 and address in PORTS and not write:
            self.event("input", address)
            if self.reads is not None:
                return next(self.reads)
            return self.pins[PORTS.index(address)]
        if address == POWER_CONTROL and width == 4:
            if not write:
                return 0xA500
            self.event("power", value, self.cpu.peek(TX, 32))
            self.terminated = True
            self.cpu.set_limit(self.cpu.steps + 4)
            return None
        return super().mmio(address, width, write, value)

    def transfer(self, frame, length=32):
        if frame is not None:
            self.cpu.poke(INPUT, frame)
        self.call(self.dispatch, INPUT if frame is not None else 0, length)
        return self.cpu.peek(TX, 32)
