"""Clock Main's final request byte during an actual user task and capture USB IN."""

from struct import pack

from board import BOARD, CONTROLLER, RX, TX, packet
from bus import ADDRESS, BUS_POINTERS, DIRECTION, DMA_IRQ
from context import SWITCH, TICK, Contexts
from diff_endpoint import BUFFER, STATE, Endpoint
from diff_kernel import KernelPair
from diff_user_task import START as USER_START, TICK as USER_TICK
from idle import IDLE_HANDLE, NAME, Startup
from kernel import READY, RUNNING, SCHEDULER, TICKS
from led import LED_DMA, LED_HANDLER, LED_IRQ, Lights
from machine import IDLE, OK, VECTORS, require
from memory import BASE, PAGE
from p33 import SET
from ram_order import RAM_SIZE
from usb import CONTROL

# With user_main allocated first, these nine physical pages contain the
# task control block and the 192-word mailbox, including its queue header.
USER_PAGES = (0x2FA80, 9 * PAGE)
SAMPLE = CONTROLLER + 944
FEEDBACK = packet(0x24, b"\x13" + bytes(5) + b"\x02")


class InputLoop(Lights, Endpoint, Startup):
    ordered_windows = ((BOARD - 8, 124), (RX - 8, LED_DMA + 244 - (RX - 8)),
                       (CONTROLLER, 6712), (STATE, 512), USER_PAGES)

    def __init__(self, **kwargs):
        super().__init__(**kwargs, queue_events=True, mock_delays=False)

    def start_workers(self):
        if self.ram_order is not None:
            self.ram_order.watch_pages(BASE, RAM_SIZE, self.spans)
        self.start_stacks()
        self.call(self.symbols.get("mailbox_init", 0x279C))
        self.write(NAME, "12s", b"user_main")
        self.entry = self.symbols.get("user_task", 0x1E0A76E)
        self.call(self.symbols.get("task_launch", 0x1E29986), self.entry, NAME)
        self.task, = self.read(RUNNING, "I")
        self.track_task(self.entry, self.task)
        self.mailbox = self.call(self.symbols.get("mailbox_find", 0x1552), self.task)
        require(self.mailbox and self.read(self.mailbox + 60, "II") == (192, 4), "User queue")
        start, length = USER_PAGES
        for address, size in self.spans(self.mailbox - 12, 12 + 80 + 768):
            require(start <= address <= start + length - size, "Mailbox outside observed pages")
        result = self.call(self.symbols.get("task_post", 0x259E), NAME, USER_START, 0, 0)
        require(result == 0 and self.read(self.mailbox + 56, "I") == (1,), "Post USER_START")

    def begin(self):
        self.start()
        self.write(CONTROLLER + 384, "I", STATE)
        self.regs[CONTROL] = 5
        self.auto_ack = True
        self.call(self.symbols.get("usb_open_endpoint", 0x1E00C7E), 0x81, 3, 0, BUFFER)
        self.write(CONTROLLER + 92, "B", 10)  # XInput
        self.write(CONTROLLER + 328, "I", 0x80)  # USB host
        self.write(CONTROLLER + 224, "B", 1)
        self.write(CONTROLLER + 348, "B", 1)
        require(Contexts.start(self, scheduler=True) == self.task, "Scheduled user task")

        # Initialize SPI2 on the task stack before entering the input loop.
        # led_start waits one tick. After the timer IRQ it returns to user_main.
        self.cpu.del_breakpoint(self.entry)
        self.cpu.set_reg("rets", self.entry)
        self.cpu.pc = self.symbols.get("led_start", 0x1E02AC4)
        self.idle()
        self.interrupt(TICK)
        self.consumed(USER_START)

    def consumed(self, command):
        # The low header byte counts arguments. Both requests have none.
        last, = self.read(self.mailbox + 12, "I")
        require(self.read(self.mailbox + 56, "I") == (0,), "User queue drained")
        require(self.read(last, "I") == (command << 8,), f"Mailbox command {command:#x}")

    def p33_access(self, op, address, value):
        if (op, address, value) != (SET, 0x80, 0x40):  # Idle clears the watchdog.
            super().p33_access(op, address, value)

    def idle(self):
        self.resume(self.cpu.pc, 250000, allow_idle=True)
        require(self.cpu.status == IDLE and self.read(RUNNING, "I") == self.read(IDLE_HANDLE, "I"),
                "Did not yield to idle")

    def pulse(self, line):
        c = self.cpu
        entries = c.get_reg("irq_entries")
        c.irq_line(line, 1)
        self.run(1)
        c.irq_line(line, 0)
        require(c.status == OK and c.get_reg("irq_entries") == entries + 1, f"IRQ {line}")

    def interrupt(self, line, budget=80000):
        # SPI and LED edges run on the scheduler's live stacks. Only the
        # last request byte may arrive during the gamepad service.
        c = self.cpu
        if c.status == IDLE:
            self.pulse(line)
            self.idle()
            return
        require(line == DMA_IRQ and self.read(RUNNING, "I") == (self.task,), "Expected DMA")

        def context():
            return c.pc, tuple(c.r), c.get_reg("sp"), c.get_reg("psr"), c.get_reg("rets")

        saved = context()
        self.pulse(line)
        self.resume(c.pc, budget, (saved[0],))
        require(context() == saved, "DMA return to interrupted sample")

    def frame(self, edge=None, request=None):
        self.packets.clear()
        now, = self.read(TICKS, "I")
        if edge:
            target = self.symbols.get(*edge)
            self.cpu.add_breakpoint(target)
            self.pulse(TICK)
            require(self.resume(self.cpu.pc, 100000, (target,)) == target, f"Missing {edge[0]}")
            require(self.remaining == 1, "Final SPI clock")
            self.clock(request[-1])
            require(self.regs[ADDRESS] == TX and self.remaining == 32, "Reply DMA")
            self.cpu.del_breakpoint(target)
            self.idle()
        else:
            self.interrupt(TICK)
        require(self.read(TICKS, "I") == (now + 1,), "Expected a single scheduler tick")
        self.consumed(USER_TICK)
        require((self.waveform is not None) == bool(self.packets), "LED frame on each input tick")
        if self.waveform is not None:
            require(self.tokens == 0, "LED transfer in flight")
            self.finish_leds()
            self.waveform = None
            require(self.tokens == 1, "LED DMA completion")
        return tuple(self.packets)


def controls(index):
    # Main sends A, B, Select, X, Y, Start and LB in adjacent mask bits.
    buttons = (0x2000, 0x1000, 0x20, 0x8000, 0x4000, 0x10, 0x100)[index]
    lx, ly, rx, ry = 128 + index * 4, 110 + index * 10, 132 + index * 2, 115 - index * 7
    lt, rt = 89 + index * 7, 34 + index * 9
    sample = pack("<5BIB6hBB", 75, lx, ly, rx, ry, 1 << (4 + index), 0, 0, 1, 2, 3, 4, 5, lt, rt)
    axes = tuple(value * 257 ^ 0x8000 for value in (lx, 255 - ly, rx, 255 - ry))
    return packet(0x24, sample), pack("<BBHBB4H6x", 0, 20, buttons, lt, rt, *axes)


def compare(elf, app):
    windows = (*InputLoop.ordered_windows, (VECTORS, 256), (SCHEDULER, 56), (READY, 268))
    pair = KernelPair(elf, app, windows, InputLoop)
    for field, name, address in (*BUS_POINTERS, (BOARD + 72, "patterns_upload", 0x1E04824),
                                 (BOARD + 88, "led_upload", 0x1E04910),
                                 (VECTORS + 4 * LED_IRQ, "led_irq", LED_HANDLER),
                                 (VECTORS + 4 * TICK, "tick_irq", 0x1E2E96C),
                                 (VECTORS + 4 * SWITCH, "context_irq", 0xF52)):
        pair.bind_pointer(field, address, name)

    def check(label):
        pair.check(label)
        for field in ("regs", "io", "events", "requests", "transfers", "usb", "packets"):
            require(getattr(pair.factory, field) == getattr(pair.rebuilt, field), f"{label}: {field}")
        require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, f"{label}: P33")

    last_request, previous = controls(0)
    for device in pair.both:
        device.begin()
        require(device.transaction(last_request) == FEEDBACK, "Main exchange")
        require(device.transaction() == FEEDBACK, "Main poll")
    check("SPI before user input")

    # USER_START posts USER_TICK after its delay. During the first 32 stick
    # updates all four axes stay centred. A changed report precedes the
    # periodic transfer, even when both packets have the same payload.
    centred = previous[:6] + bytes(14)
    for expected in ((), (bytes([0, 20, 1]) + bytes(17), centred, centred), (centred,),
                     (centred,), (previous, previous)):
        for device in pair.both:
            require(device.frame() == expected, "XInput warm-up")
        check("SPI to XInput warm-up")

    # The last column is the offset of the first new byte in the USB report.
    edges = (("sample_lx", 0x1E04740, 6), ("sample_ly", 0x1E04754, 8),
             ("sample_rx", 0x1E0476C, 10), ("sample_ry", 0x1E04780, 12),
             ("sample_lt", 0x1E04804, 4), ("sample_rt", 0x1E04814, 5))
    for i, (name, address, split) in enumerate(edges, 1):
        request, current = controls(i)
        mixed = previous[:split] + current[split:]
        if split >= 6:
            # The other eight stick updates see all four new axes.
            sticks = previous[:6] + current[6:]
            expected = ((mixed,) if split > 6 else ()) + (sticks, current, current)
            following = (current,)
        else:
            # Buttons were already sampled. LT may also belong to the old packet.
            expected, following = (mixed, mixed), (current, current)
        for device in pair.both:
            device.select(True)
            for byte in request[:-1]:
                device.clock(byte)
            require(device.frame() == (previous,), "Partial request changed USB")
            require(device.load(SAMPLE, 24) == last_request[4:28], "Incomplete Main sample")
            require(device.frame((name, address), request) == expected, f"USB during {name}")
            require(device.load(SAMPLE, 24) == request[4:28], "Full Main sample")
            reply = bytes(device.clock(0) for _ in range(32))
            device.select(False)
            require(reply == FEEDBACK, "SPI response after preemption")
            require(not device.phase and device.regs[DIRECTION] & 32, "Release MISO")
            require(device.frame() == following, "Next complete USB report")
        check(f"SPI DMA during {name}")
        last_request, previous = request, current
    return pair.results()
