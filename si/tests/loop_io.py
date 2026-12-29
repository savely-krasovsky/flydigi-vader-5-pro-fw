"""Hardware events delivered between two consecutive user task iterations."""

from addresses import field
from board import PORTS, RX, TX, controller
from bus import ACK, ADDRESS, CLEAR, COUNT, DMA_IRQ, EDGE, LED_SPI, PENDING, PORT_IRQ, SPI, STATUS
from kernel import RUNNING, SELECTED
from led import LED_DMA, LED_IRQ
from machine import IDLE, VECTORS, require
from memory import MMU, PAGE, SWI_CLEAR


class TimedFrame:
    """Deliver one hardware event after a chosen number of guest steps, or right
    after the step that makes a condition true."""
    deadline = None
    condition = None
    irq_times = None

    def run(self, count):
        if self.condition is not None:
            steps = super().run(1)
            if self.condition():
                self.condition = None
                self.deliver()
            return steps
        if self.deadline is not None:
            remaining = self.deadline - self.cpu.steps
            require(remaining >= 0, "Missed input event")
            if remaining:
                count = min(count, remaining)
            else:
                self.deadline = None
                self.deliver()
        return super().run(count)

    def run_with_event(self, frame, when, deliver):
        if callable(when):
            self.condition = when
        else:
            self.deadline = self.cpu.steps + when
        self.deliver = deliver
        reports = frame()
        self.deliver = None
        require(self.deadline is self.condition is None, "Expected a hardware event during input")
        return reports

    def run_with_irq(self, frame, when, line, stage):
        # A predicated instruction group can postpone entry. Keep the
        # line high until the real interrupt vector starts executing.
        def entered(*_):
            self.cpu.irq_line(line, 0)
            self.irq_times[line].append(self.cpu.steps)

        def assert_line():
            nonlocal asserted
            asserted = self.cpu.steps
            stage()
            self.cpu.irq_line(line, 1)

        if self.irq_times is None:
            self.irq_times = {}
        if line not in self.irq_times:
            self.irq_times[line] = []
            handler, = self.read(VECTORS + 4 * line, "I")
            self.observe_call(handler, entered)
        self.irq_times[line].clear()
        asserted = None
        reports = self.run_with_event(frame, when, assert_line)
        require(len(self.irq_times[line]) == 1, f"Expected one IRQ {line}")
        return reports, self.irq_times[line][0] - asserted


def becomes(cpu, address, data):
    """The condition that the memory has just received these bytes."""
    return lambda: cpu.load(address, len(data)) == data


class FrameLoop(TimedFrame):
    waveform = None
    tracking = False
    reschedule = None
    switches = 0

    def mmio(self, address, width, write, value):
        if self.tracking and address == MMU and self.cpu.get_reg("icfg") & 1:
            self.track_switch()
        result = super().mmio(address, width, write, value)
        if not write:
            return result
        if address == LED_SPI + 8:
            self.regs[LED_SPI] |= PENDING
        elif address == LED_SPI + 16:
            require(value == 241 and self.regs[LED_SPI+12] == self.at(LED_DMA), "LED DMA range")
            self.waveform = self.load(LED_DMA, value)
        elif address in (LED_SPI, SPI) and value & CLEAR:
            self.regs[address] &= ~(PENDING | CLEAR)
        elif address == ACK:
            self.regs[STATUS] &= ~value
        elif address == SWI_CLEAR and self.reschedule is not None:
            self.check_switch()
        return result

    def track_switch(self):
        if self.reschedule is not None:
            return
        old, = self.read(RUNNING, "I")
        new, = self.read(SELECTED, "I")
        if old == new:
            return

        def spare(task):
            pointer, words = self.read(task, "II")
            base, = self.read(task+field("Task.stack"), "I")
            require(base+PAGE <= pointer < base+words*4, "Task stack bounds")
            return (pointer-base)//PAGE - 1

        self.reschedule = len(self.io), old, new, spare(old), spare(new)

    def check_switch(self):
        # A suspended function's stack depth can change by a page between
        # builds. Check the exact MMU operations each switch requires before
        # comparing the scheduler's task order and all remaining I/O.
        start, old, new, before, after = self.reschedule
        self.reschedule = None
        update = [(MMU, 4, False, None), (MMU, 4, True, 17),
                  (MMU, 4, False, None), (MMU, 4, True, 1)]
        require(self.io[start:-1] == update * (1 + (before != after)), "Stack page updates")
        self.io[start:-1] = [("switch", old, new)]
        self.switches += 1

    def pulse(self, line):
        c = self.cpu
        entries = c.get_reg("irq_entries")
        c.irq_line(line, 1)
        self.run(1)
        c.irq_line(line, 0)
        require(c.get_reg("irq_entries") == entries+1, f"IRQ {line} not taken")

    def spi_edge(self, line):
        # Deliver SPI interrupts on the running scheduler's real stacks.
        c = self.cpu
        gamepad = c.pc
        if line == PORT_IRQ:
            self.regs[STATUS] |= 1
        else:
            self.regs[SPI] |= PENDING
        self.pulse(line)
        require(self.resume(c.pc, 50000, (gamepad,)) == gamepad, "SPI handler return")

    def spi_select(self, active, *, read=False):
        if active:
            require(self.regs[EDGE] & 1, "Missing chip select edge")
            self.regs[PORTS[1]] = 0xffffffff
        self.regs[PORTS[2]] = (0 if active else 4) | (8 if read else 0)
        self.spi_edge(PORT_IRQ)

    def begin_request(self, frame):
        self.spi_select(True)
        require(self.regs[ADDRESS] == self.at(RX) and self.regs[COUNT] == len(frame),
                "Main request DMA")
        self.store(RX, frame)

    def finish_reply(self):
        require(self.regs[ADDRESS] == self.at(TX) and self.regs[COUNT] == 32, "SI response DMA")
        reply = self.load(TX, 32)
        self.spi_edge(DMA_IRQ)
        self.spi_select(False)
        require(self.read(controller("transfer"), "I") == (0,), "SPI did not become idle")
        return reply

    def transaction(self, frame):
        self.begin_request(frame)
        self.spi_edge(DMA_IRQ)
        return self.finish_reply()

    def timed_transaction(self, sample, when, advance=None):
        """Assert RX DMA completion while an input frame is in progress."""
        def complete():
            self.regs[SPI] |= PENDING

        self.begin_request(sample)
        trace, delay = self.run_with_irq(advance or self.next_frame, when, DMA_IRQ, complete)
        return trace, self.finish_reply(), delay

    def preempt_input(self, line):
        """Run the IRQ and any tasks it wakes up to the interrupted service."""
        self.pulse(line)
        return self._resume_input(0)

    def next_frame(self, ticks=1):
        """Run to the next pass of the input task. It takes more than one
        tick when the task waits on its way."""
        return self._resume_input(ticks)

    def _resume_input(self, expected_ticks):
        c = self.cpu
        self.tracking = True
        gamepad = self.symbols["gamepad_service"]
        port = self.symbols["controller_receive"]
        reply = self.symbols["transport_send"]
        packets = []
        ticks = 0
        for _ in range(64):
            pc = self.resume(c.pc, 300000, (port, reply, gamepad), allow_idle=True)
            if pc == gamepad:
                require(ticks == expected_ticks, f"Input resumed after {ticks} ticks")
                return packets
            elif pc in (port, reply):
                kind, packet, length = c.r[:3]
                # A command or an event has at most 258 bytes. An ACL packet
                # has its header and a frame of the MTU that the pad asks for.
                limit = 4 + 4 + 672 if kind == 2 else 258
                require(2 <= length <= limit, "HCI transfer")
                packets.append((kind, self.load(packet, length)))
            else:
                require(expected_ticks and c.status == IDLE, "Unexpected idle before input")
                if self.waveform is not None:
                    packets.append(("led", self.waveform))
                    self.waveform = None
                    self.regs[LED_SPI] |= PENDING
                    self.pulse(LED_IRQ)
                else:
                    self.tick()
                    ticks += 1
        raise AssertionError("Gamepad service did not recur")
