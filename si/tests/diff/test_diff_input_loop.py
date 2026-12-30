"""Clock Main's final request byte during an actual user task and capture USB IN."""

from collections import Counter
from struct import pack

from addresses import at, field, size
from baseband import register_value, registers
from board import CONTROLLER, CONTROLLER_SIZE, TX, controller, packet
from bus import ADDRESS, BUS_POINTERS, DIRECTION, DMA_IRQ
from context import SWITCH, TICK, Contexts
from idle import IDLE_HANDLE, NAME, Startup
from kernel import RUNNING, SCHEDULER_RAM, TICKS
from led import LED_IRQ, Lights
from loop_io import TimedFrame
from machine import IDLE, OK, VECTORS, require
from memory import PAGE
from p33 import SET
from stack_trace import StackPair
from test_diff_endpoint import ADDRESS as USB_ADDRESS, STATE, TX as USB_TX
from test_diff_kernel import KernelPair
from test_diff_usb_irq import IRQ as USB_IRQ, RX_DMA, TX_DMA, UsbPort
from test_diff_user_task import START as USER_START, TICK as USER_TICK
from usb import CONTROL, DEVICE, WORK

# With user_main allocated first, these nine physical pages contain the
# task control block and the 192-word mailbox, including its queue header.
USER_PAGES = (0x2FA80, 9 * PAGE)
SAMPLE = controller("sample")
POWER_ONLY = packet(0x24, b"\x33" + bytes(5) + b"\x01")
XINPUT_FEEDBACK = packet(0x24, b"\x11" + bytes(5) + b"\x02")

class InputLoop(Lights, UsbPort, Startup):
    windows = tuple((at(name), size(name)) for name in (
        "runtime", "sniff_window", "board", "firmware_revision", "feedback_ticks",
        "feedback_left", "feedback_right", "wake_samples", "main_rx", "main_tx",
        "pattern_buffer", "color_buffer", "led_dma", "usb_bulk", "hid_rx",
    )) + ((CONTROLLER, CONTROLLER_SIZE), (STATE, WORK + 1024 - STATE), USER_PAGES)

    def __init__(self, **kwargs):
        super().__init__(**kwargs, queue_events=True, mock_delays=False)

    def start_workers(self):
        self.start_stacks()
        self.call("mailbox_init")
        self.write(NAME, "12s", b"user_main")
        self.entry = self.symbols["user_task"]
        self.call("task_create", self.entry, 0, NAME)
        self.task, = self.read(RUNNING, "I")
        self.track_task(self.entry, self.task)
        self.mailbox = self.call("mailbox_find", self.task)
        require(self.mailbox and
                self.read(self.mailbox + field("Queue.capacity"), "II") == (192, 4), "User queue")
        start, length = USER_PAGES
        for address, count in self.spans(self.mailbox - field("Mailbox.queue"),
                                         size("Mailbox") + 768):
            require(start <= address <= start + length - count, "Mailbox outside observed pages")
        result = self.call("os_taskq_post_type", NAME, USER_START, 0, 0)
        require(result == 0 and self.read(self.mailbox + field("Queue.count"), "I") == (1,),
                "Post USER_START")

    def begin(self, mode, configure=True):
        self.start()
        self.install()
        self.regs[CONTROL] = 5
        self.write(controller("mode"), "B", mode)
        self.write(controller("usb_parts"), "I", self.symbols["hid_configure"])
        self.write(DEVICE + field("UsbDevice.setup"), "I", self.symbols["usb_standard"])
        self.write(controller("input_power"), "B", 1)
        require(Contexts.start(self, scheduler=True) == self.task, "Scheduled user task")

        # Initialize SPI2 on the task stack before entering the input loop.
        # led_start waits one tick. After the timer IRQ it returns to user_main.
        self.cpu.del_breakpoint(self.entry)
        self.cpu.set_reg("rets", self.entry)
        self.cpu.pc = self.symbols["led_start"]
        self.idle()
        self.interrupt(TICK)
        self.consumed(USER_START)

        # Start with just the control endpoint enabled. Configuration
        # must install the interrupt OUT handler and both DMA addresses.
        self.pulse(bus=4, tx=0, tx_mask=1, rx_mask=0)
        self.setup_device(5, 17)  # SET_ADDRESS
        self.usb[0, USB_TX] = 0
        self.pulse(tx_mask=1, rx_mask=0)
        require(self.usb[0] == 17, "USB address after status stage")
        if not configure:
            return
        self.setup_device(9, 1)  # SET_CONFIGURATION
        self.check_configuration()

    def check_configuration(self):
        require(self.read(controller("link_state"), "B") == (1,), "USB link after configuration")
        require(self.regs[USB_ADDRESS + 4] == self.at(TX_DMA), "EP1 transmit buffer")
        require(self.regs[USB_ADDRESS + 16] == self.at(RX_DMA) and self.usb[9] & 4,
                "EP2 interrupt OUT")
        self.auto_ack = True

    def stage_setup(self, command, value):
        self.store(self.regs[USB_ADDRESS], pack("<BBHHH", 0, command, value, 0, 0))
        self.usb[0, USB_TX] = 1
        self.stage_irq(tx_mask=1, rx_mask=0)

    def setup_device(self, command, value):
        self.stage_setup(command, value)
        self.interrupt(USB_IRQ, budget=40000)

    def stage_output(self, data):
        self.store(self.regs[USB_ADDRESS + 16], data)
        self.usb.update({(2, 20): 1, (2, 22): len(data), (2, 23): 0})
        self.stage_irq(tx=0, rx=4, tx_mask=self.usb[7], rx_mask=self.usb[9])

    def output(self, data):
        self.stage_output(data)
        self.interrupt(USB_IRQ, budget=40000)

    def consumed(self, command):
        # The low header byte counts arguments. Both requests have none.
        last, = self.read(self.mailbox + field("Queue.last_read"), "I")
        require(self.read(self.mailbox + field("Queue.count"), "I") == (0,), "User queue drained")
        require(self.read(last, "I") == (command << 8,), f"Mailbox command {command:#x}")

    def p33_access(self, op, address, value):
        if (op, address, value) != (SET, 0x80, 0x40):  # Idle clears the watchdog.
            super().p33_access(op, address, value)

    def idle(self):
        self.resume(self.cpu.pc, 250000, allow_idle=True)
        require(self.cpu.status == IDLE and self.read(RUNNING, "I") == self.read(IDLE_HANDLE, "I"),
                "Did not yield to idle")

    def signal(self, line):
        """Enter the interrupt and return the context it interrupted."""
        c = self.cpu
        entries = c.get_reg("irq_entries")
        c.irq_line(line, 1)
        # A critical section or a group of predicated instructions postpones it.
        for _ in range(200):
            stack = c.get_reg("sp")
            self.run(1)
            if c.get_reg("irq_entries") != entries:
                break
        c.irq_line(line, 0)
        require(c.status == OK and c.get_reg("irq_entries") == entries + 1, f"IRQ {line}")
        return self.context(c.get_reg("reti"), stack)

    def context(self, pc, stack):
        return pc, tuple(self.cpu.r), stack, self.cpu.get_reg("rets")

    def interrupt(self, line, budget=80000):
        # SPI and LED edges run on the scheduler's live stacks. Only the
        # last request byte may arrive during the gamepad service.
        c = self.cpu
        if c.status == IDLE:
            self.signal(line)
            self.idle()
            return
        require(line == DMA_IRQ and self.read(RUNNING, "I") == (self.task,), "Expected DMA")
        saved = self.signal(line)
        c.add_breakpoint(saved[0])
        self.resume(c.pc, budget, (saved[0],))
        while c.get_reg("sp") != saved[2]:
            # The interrupt called the function that it had interrupted.
            self.resume(c.pc, budget, (saved[0],))
        c.del_breakpoint(saved[0])
        require(self.context(c.pc, c.get_reg("sp")) == saved, "DMA return to interrupted sample")

    def start_request(self, request):
        self.select(True)
        for byte in request[:-1]:
            self.clock(byte)

    def reply(self):
        reply = bytes(self.clock(0) for _ in range(32))
        self.select(False)
        require(not self.phase and self.regs[DIRECTION] & 32, "Release MISO")
        return reply

    def frame(self, edge=None, request=None):
        self.packets.clear()
        now, = self.read(TICKS, "I")
        if edge:
            target = self.symbols[edge]
            self.cpu.add_breakpoint(target)
            self.signal(TICK)
            require(self.resume(self.cpu.pc, 100000, (target,)) == target, f"Missing {edge}")
            self.cpu.del_breakpoint(target)
            require(self.remaining == 1, "Final SPI clock")
            self.clock(request[-1])
            require(self.regs[ADDRESS] == self.at(TX) and self.remaining == 32, "Reply DMA")
            self.idle()
        else:
            self.interrupt(TICK)
        require(self.read(TICKS, "I") == (now + 1,), "Expected a single scheduler tick")
        self.consumed(USER_TICK)
        require((self.waveform is not None) == (now > 1), "LED frame on each input tick")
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

class TimedInputLoop(TimedFrame, InputLoop):
    def frame_at(self, steps, deliver):
        return self.run_with_event(self.frame, steps, deliver)

    def usb_frame(self, steps, stage):
        return self.run_with_irq(self.frame, steps, USB_IRQ, stage)

    def spi_frame(self, request, steps):
        self.start_request(request)
        reports = self.frame_at(steps, lambda: self.clock(request[-1]))
        return reports, self.reply()

class InputPair(KernelPair):
    def __init__(self, elf, app, mode, *, configure=True, model=InputLoop):
        windows = (*InputLoop.windows, (VECTORS, 256), *SCHEDULER_RAM)
        super().__init__(elf, app, windows, model)
        pointers = (*BUS_POINTERS, (at("board", "animation.complete"), "patterns_upload"),
                    (at("board", "colors.complete"), "led_upload"),
                    (controller("usb_rx[2]"), "hid_receive"),
                    (controller("usb_parts"), "hid_configure"),
                    (DEVICE + field("UsbDevice.setup"), "usb_standard"),
                    (VECTORS + 4 * USB_IRQ, "usb0_g_isr"),
                    (VECTORS + 4 * LED_IRQ, "led_irq"),
                    (VECTORS + 4 * TICK, "tick_irq"),
                    (VECTORS + 4 * SWITCH, "context_irq"))
        for pointer, name in pointers:
            self.bind_pointer(pointer, name)
        for device in self.both:
            device.begin(mode, configure)
            self.follow_task(device.task)
        self.check(f"Scheduled USB initialization in mode {mode}")

    def check(self, label):
        super().check(label)
        require(self.factory.regs == registers(self.rebuilt), f"{label}: regs")
        # The trace mixes SPI events with raw MMIO accesses from the USB port.
        io = [(*event[:3], register_value(self.rebuilt, event[0], event[3]))
              if isinstance(event[0], int) else event for event in self.rebuilt.io]
        require(self.factory.io == io, f"{label}: I/O")
        for name in ("events", "requests", "transfers", "usb",
                     "control_packets", "packets"):
            require(getattr(self.factory, name) == getattr(self.rebuilt, name), f"{label}: {name}")
        require(self.factory.p33.accesses == self.rebuilt.p33.accesses, f"{label}: P33")

def test_input_loop(elf, app):
    pair = InputPair(elf, app, 10)
    stacks = StackPair(*pair.both)
    last_request, previous = controls(0)
    for device in pair.both:
        require(device.transaction(last_request) == XINPUT_FEEDBACK, "Main exchange")
        require(device.transaction() == XINPUT_FEEDBACK, "Main poll")
    pair.check("SPI before user input")

    # USER_START posts USER_TICK after its delay. During the first 32 stick
    # updates all four axes stay centred. A changed report precedes the
    # periodic transfer, even when both packets have the same payload.
    centred = previous[:6] + bytes(14)
    for expected in ((), (bytes([0, 20, 1]) + bytes(17), centred, centred), (centred,),
                     (centred,), (previous, previous)):
        for device in pair.both:
            require(device.frame() == expected, "XInput warm-up")
        pair.check("SPI to XInput warm-up")

    # The last column is the offset of the first new byte in the USB report.
    edges = (("sample_lx", 6), ("sample_ly", 8), ("sample_rx", 10), ("sample_ry", 12),
             ("sample_lt", 4), ("sample_rt", 5))
    for i, (name, split) in enumerate(edges, 1):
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
            device.start_request(request)
            require(device.frame() == (previous,), "Partial request changed USB")
            require(device.load(SAMPLE, 24) == last_request[4:28], "Incomplete Main sample")
            require(device.frame(name, request) == expected, f"USB during {name}")
            require(device.load(SAMPLE, 24) == request[4:28], "Full Main sample")
            require(device.reply() == XINPUT_FEEDBACK, "SPI response after preemption")
            require(device.frame() == following, "Next complete USB report")
        pair.check(f"SPI DMA during {name}")
        stacks.check()
        last_request, previous = request, current
    stacks.finish(tasks=2)
    return pair.results()

SWITCH_MOTION = pack("<6h", 3, -4, 5, 0, -1, 2)
SILENT_BAND = bytes.fromhex("00 01 40 40")
ACTIVE_BAND = bytes.fromhex("80 40 41 40")
SWITCH_LEFT = b"\x10\x00" + ACTIVE_BAND + SILENT_BAND
SWITCH_RIGHT = b"\x10\x01" + SILENT_BAND + ACTIVE_BAND

def switch_feedback(motors):
    return packet(0x24, bytes([0x13, 0, 0, 0, 0, 0, 2, 0, *motors]))

class SwitchPair(InputPair):
    def __init__(self, elf, app, *, model=InputLoop):
        super().__init__(elf, app, 18, model=model)
        self.request, _ = controls(0)

    def send(self, *reports):
        for device in self.both:
            for number, report in enumerate(reports, 1):
                payload = report.ljust(64, b"\0")
                device.output(payload)
                require(device.read(controller("hid_ready_mask"), "B") ==
                        ((1 << number) - 1,), "HID ready banks")
                require(device.load(controller(f"hid_mailbox[{number-1}]"), 64) == payload,
                        "Host packet in the selected HID bank")
        self.check("USB interrupt OUT to Switch inbox")

    def tick(self, prefix, pending=0):
        for device in self.both:
            reports = device.frame()
            require(device.read(controller("hid_ready_mask"), "B") == (pending,),
                    "HID bank consumption order")
            require(len(reports) == int(bool(prefix)), "Switch USB report count")
            if reports:
                require(len(reports[0]) == 64 and reports[0].startswith(prefix),
                        f"Switch USB prefix {prefix.hex()}")
        self.check("Switch host command on user tick")

    def start_standard(self):
        for device in self.both:
            device.write(controller("rumble.profile"), "B", 184)  # Default motor profile
            require(device.transaction(self.request) == switch_feedback((0, 0)), "Switch exchange")
        self.tick(b"")
        self.tick(b"\x81\x01\0\x03")
        self.send(b"\x80\x02", b"\x80\x03")
        self.tick(b"\x81\x02", 2)
        self.tick(b"\x81\x03")

        # Standard reports, IMU enable and vibration enable.
        for counter, command in enumerate((3, 0x40, 0x48)):
            argument = 0x30 if command == 3 else 1
            self.send(bytes([1, counter]) + SILENT_BAND * 2 + bytes([command, argument]))
            self.tick(b"\x21")
            require(self.factory.packets[0][13:15] == bytes([0x80, command]), "Subcommand ACK")
        self.tick(b"\x30")
        require(self.factory.packets[0][13:49] == SWITCH_MOTION * 3, "Enabled motion history")

def test_switch(elf, app):
    pair = SwitchPair(elf, app)
    pair.start_standard()
    previous = SWITCH_MOTION
    history = previous * 3
    request = pair.request

    # Main learns each new level from a full exchange. Polling alone
    # retains the board's previous levels even after a motor starts.
    motors = (0, 0)
    for number, command in enumerate((SWITCH_LEFT, SWITCH_RIGHT)):
        pair.send(command)
        pair.tick(b"")
        for device in pair.both:
            require(device.transaction() == switch_feedback(motors), "Poll before sample")
        motors = (204, 204 if number else 0)
        for device in pair.both:
            require(device.read(controller("motors"), "BB") == motors, "Switch motor kick")
            require(device.transaction(request) == switch_feedback(motors), "Published feedback")
            require(device.transaction() == switch_feedback(motors), "Poll after sample")
        pair.check("Switch motor feedback in Main reply")

    # Each halfword is latched separately, acceleration before angular velocity.
    axes = ("sample_accel_x", "sample_accel_y", "sample_accel_z",
            "sample_gyro_x", "sample_gyro_y", "sample_gyro_z")
    for tick_number, edge in enumerate(axes, 1):
        x = 257 * tick_number
        imu = pack("<6h", -x, 2 * x, 3 * x, 4 * x, -5 * x, 6 * x)
        incoming = packet(0x24, request[4:14] + imu + request[26:28])
        motion = pack("<6h", 4 * x, 5 * x, 6 * x, -x, -2 * x, 3 * x)
        split = 2 * (tick_number - 1)
        history = history[12:] + previous[:split] + motion[split:]
        for device in pair.both:
            device.start_request(incoming)
            reports = device.frame(edge, incoming)
            require(len(reports) == 1 and reports[0][0] == 0x30, "Switch input over EP1")
            require(reports[0][13:49] == history, "Three successive motion samples")
            # SPI publishes before the current tick advances the motor timers.
            require(device.reply() == switch_feedback(motors), "Feedback during motion sampling")
        motors = (204, 254 if tick_number >= 5 else 204)
        for device in pair.both:
            require(device.read(controller("motors"), "BB") == motors, "Five-tick right motor kick")
        pair.check(f"SPI DMA during {edge}")
        previous = motion

    # With both banks full, a third OUT replaces bank zero. The user task
    # drains bank zero first, so the third request is answered before the second.
    second = b"\x80\x02" + b"\x22"*62
    third = b"\x80\x03" + b"\x33"*62
    pair.send(b"\x80\x01", second)
    for device in pair.both:
        device.output(third)
        require(device.read(controller("hid_ready_mask"), "B") == (3,), "Both HID banks ready")
        require(device.read(controller("hid_bank"), "B") == (1,), "Next OUT targets bank one")
        require(device.load(controller("hid_mailbox"), 128) == third + second,
                "Third OUT replaces only bank zero")
    pair.check("Three USB OUT interrupts before a user tick")
    pair.tick(b"\x81\x03", 2)
    pair.tick(b"\x81\x02")
    return pair.results()

def test_update_pause(elf, app):
    pair = InputPair(elf, app, 10)
    request, expected = controls(1)
    for device in pair.both:
        require(device.frame() == (), "Initial user delay")
        # Start with input paused. No image transfer is needed to run the timeout.
        device.write(controller("input_paused_for_update"), "B", 1)
    pair.check("Pause the scheduled input loop")

    # USER_TICK delays one tick before checking the flag, then two more
    # before incrementing the counter. The SPI interrupt remains live.
    for tick in range(1, 304):
        for device in pair.both:
            device.interrupt(TICK)
            require(device.read(controller("update_pause_count"), "I") == (tick // 3 % 101,),
                    "Pause counter")
            require(device.read(controller("input_paused_for_update"), "B") == (int(tick < 303),),
                    "Pause expiry")
            require(device.read(controller("link_state"), "B") == (1,), "USB remains configured")
            require(device.read(controller("usb_idle"), "I") == (0,), "USB stays active")
            require(not device.packets and device.waveform is None, "Paused USB and LED output")
        if tick == 300:
            for device in pair.both:
                device.consumed(USER_TICK)
                require(device.transaction(request) == XINPUT_FEEDBACK, "Main during input pause")
                require(device.load(SAMPLE, 24) == request[4:28], "Main sample while paused")
            pair.check("Main during the last paused iteration")
    pair.check("Input timeout after 101 iterations")

    centred = expected[:6] + bytes(14)
    for device in pair.both:
        require(device.frame() == (bytes([0, 20, 1]) + bytes(17), centred, centred),
                "First XInput reports use Main's queued sample")
    pair.check("USB resumes on the next user tick")
    return pair.results()

def usb_during_reply(device, frame, expected, stage, *, steps=None):
    """An equal-priority USB IRQ must wait for SPI to arm the current response."""
    cpu = device.cpu
    link = device.read(controller("link_state"), "B")
    entered = []

    def queue_usb(*_):
        if not entered:
            entered.append(cpu.get_reg("irq_entries"))
            stage()
            cpu.irq_line(USB_IRQ, 1)

    def before_usb(*_):
        cpu.irq_line(USB_IRQ, 0)
        require(entered and cpu.get_reg("irq_entries") == entered[0] + 1,
                "Expected USB as the next interrupt after SPI")
        require(device.regs[ADDRESS] == device.at(TX) and device.load(TX, 32) == expected,
                "USB preempted the SPI response")
        require(device.read(controller("link_state"), "B") == link,
                "USB configuration changed before IRQ")
        entered.append(cpu.get_reg("irq_entries"))

    handler, = device.read(VECTORS + 4 * USB_IRQ, "I")
    device.observe_call(device.report, queue_usb)
    device.observe_call(handler, before_usb)
    if steps is None:
        reports, reply = (), device.transaction(frame)
    else:
        reports, reply = device.spi_frame(frame, steps)
    require(len(entered) == 2, "Missing or repeated USB interrupt")
    require(reply == expected, "USB changed the pending SPI reply")
    return reports

def configure_during_reply(device, frame):
    require(device.read(controller("link_state"), "B") == (0,), "USB already configured")
    usb_during_reply(device, frame, POWER_ONLY, lambda: device.stage_setup(9, 1))
    device.check_configuration()
    require(device.transaction(frame) == XINPUT_FEEDBACK, "Main missed the USB connection")

def test_pending_usb(elf, app):
    results = Counter()
    coverage = set()
    for kind, frame in (("request", controls(0)[0]), ("poll", None)):
        pair = InputPair(elf, app, 10, configure=False)
        for device in pair.both:
            configure_during_reply(device, frame)
        pair.check(f"USB setup deferred during Main {kind}")
        counts, visited = pair.results()
        results.update(counts)
        coverage.update(visited)
    return results, coverage
