"""Run matched pin changes, partial clocks and interrupt pulses through both SPI stacks."""

import itertools
import random
from collections import Counter

from addresses import at, size
from baseband import registers
from board import BOARD, CONTROLLER, CONTROLLER_SIZE, RX, controller, packet
from bus import (BUS_POINTERS, CLOCKS, COUNT, DMA_IRQ, EDGE, ENABLE_IRQ, PENDING, PHASE, PORT_IRQ,
                 REGISTERS, SPI, Bus)
from dongle_start import run_stage
from kernel import LOCK_DEPTH
from machine import IRQ_CONTROL, VECTORS, require
from test_diff_kernel import KernelPair


class TransferBus(Bus):
    buffers = ((BOARD, size("runtime")), (at("sniff_window"), size("sniff_window")),
               (at("board"), size("board")), (at("firmware_revision"), 8),
               (RX, 32), (at("main_tx"), 32), (at("pattern_buffer"), 8))
    windows = (*buffers, (CONTROLLER, CONTROLLER_SIZE))

    def wait_for_controller(self, retries):
        # Start at the return from controller_launch. Each failed post to
        # the controller mailbox must delay the next attempt by two ticks.
        polls = 0

        def ready(*_):
            nonlocal polls
            polls += 1
            require(not self.io, "SPI setup before controller acknowledgement")
            self.event("ready")
            return int(polls > retries)

        self.hook("controller_wait_ready", ready)
        run_stage(self, self.startup_image, "controller_launch", "mapping_validate")
        require(self.events == [("ready",), ("delay", 2)]*retries + [("ready",)],
                "Controller readiness polls and retry delays")
        require(self.io and self.read(controller("select_enabled"), "B") == (1,),
                "SPI enabled after readiness")


def test_bus(elf, app):
    # Interrupt entry needs a flat vector table. Verify the complete table
    # after each transfer and trace reads and writes to all callback slots.
    pair = KernelPair(elf, app, (*TransferBus.windows, (VECTORS, 256)), TransferBus)
    for field, symbol in BUS_POINTERS:
        pair.bind_pointer(field, symbol)
    rng = random.Random(0x1E0413A)

    def check(label, run, *, phase=0, gates=31, initial=None, retries=None):
        regs = {a: rng.getrandbits(32) for a in sorted(REGISTERS)}
        regs[SPI] &= 0x3FFF
        pins = [rng.getrandbits(16) for _ in range(3)]
        state = [(addr, rng.randbytes(length)) for addr, length in
                 (*TransferBus.buffers, (CONTROLLER, 5008))]
        statuses = []
        for bus in pair.both:
            bus.io.clear()
            bus.regs = regs.copy()
            bus.pins = pins.copy()
            for addr, data in state:
                bus.store(addr, data)
            bus.write(PHASE, "I", phase)
            if retries is None:
                bus.start()
            else:
                bus.wait_for_controller(retries)
            # No other callbacks for the chunk ports are installed here.
            bus.store(at("board", "animation"), bytes(size("Upload")))
            bus.store(at("board", "colors"), bytes(size("Upload")))
            for bit, callback in enumerate(("report", "receive", "stage", "on_select")):
                if not gates & (1 << bit):
                    bus.write(controller(callback), "I", 0)
            bus.write(controller("both_edges"), "B", int(bool(gates & 16)))
            if initial:
                bus.store(RX, initial)
            result = run(bus)
            statuses.append((result, registers(bus), bus.io, bus.events, bus.remaining))
        left, right = statuses
        for field, actual, expected in zip(("result", "registers", "I/O", "events", "DMA"),
                                           right, left, strict=True):
            if actual != expected:
                where = f"{label} {pair.counts[label]} phase {phase} gates {gates}, {field}"
                if isinstance(actual, list):
                    first = next((i for i, (a, b) in enumerate(zip(actual, expected)) if a != b),
                                 min(len(actual), len(expected)))
                    actual, expected = actual[first:first+1], expected[first:first+1]
                    where += f" at index {first}"
                raise AssertionError(f"{where}: {str(actual)[:240]} != {str(expected)[:240]}")
        pair.check(label)

    for _ in range(16):
        check("bus setup", lambda bus: None, phase=rng.getrandbits(32))
    for gates in range(32):
        for phase, pending in itertools.product((0, 1, 2, 3, 4, 0xFFFFFFFF), (False, True)):
            check("DMA IRQ", lambda bus: bus.irq(DMA_IRQ, pending), phase=phase, gates=gates,
                  initial=packet(0x24, rng.randbytes(24)))
        for active, read, pending in itertools.product((False, True), repeat=3):
            def edge(bus):
                bus.pins[2] = (bus.pins[2] & ~12) | (not active) << 2 | read << 3
                bus.regs[EDGE] = (bus.regs[EDGE] & ~1) | active
                bus.irq(PORT_IRQ, pending)
            check("port IRQ", edge, phase=rng.randrange(4), gates=gates)
    for length in range(65):
        def truncate(bus):
            bus.select(True)
            data = packet(0x24, bytes(range(24))) + bytes(32)
            result = bytes(bus.clock(b) for b in data[:length])
            bus.select(False)
            return result
        check("clock count", truncate)
    for _ in range(64):
        frame = bytearray(packet(0x23, rng.randbytes(16)))
        frame[rng.randrange(32)] ^= 1 << rng.randrange(8)
        check("corrupt transfer", lambda bus: bus.transaction(frame))
    for command in (None, 0x20, 0x22, 0x23, 0x24, 0x31, 0x32, 0x33, 0xFF):
        for gates in range(8):
            frame = None if command is None else packet(command, bytes(range(24)))
            check("SPI transaction", lambda bus: bus.transaction(frame), gates=gates | 24)

    # The chip-select callback runs before the IRQ samples the two gates.
    # Change both during dispatch, including noncanonical true bytes.
    for enabled, both, active in itertools.product((0, 1, 2), (0, 1, 255), (0, 1)):
        def rearm(bus):
            def select(*_):
                bus.write(controller("select_enabled"), "B", enabled)
                bus.write(controller("both_edges"), "B", both)

            bus.hook("bus_select", select)
            bus.write(controller("select_enabled"), "B", not enabled)
            bus.write(controller("both_edges"), "B", not both)
            before = (bus.regs[EDGE] & ~1) | active
            bus.regs[EDGE] = before
            bus.irq(PORT_IRQ)
            require(bus.regs[EDGE] == before ^ bool(enabled and both), "Rearm after callback")

        check("port IRQ after selection", rearm)
    for retries in (0, 1, 3):
        check("bus readiness", lambda bus: None, retries=retries)
    return pair.results()


def test_poll_time(elf, app):
    # Main lowers chip select, waits a fixed time and clocks the report out.
    # Until the chip-select interrupt has built the report and started the
    # DMA, Main reads nothing valid. The factory image is the one measure of
    # how long that may take: a build that needed an eighth more instructions
    # lost five polls in eighteen thousand on a controller. Allow a twentieth.
    factory, rebuilt = Bus(app=app), Bus(elf=elf)
    counts = Counter()
    for bus in (factory, rebuilt):
        bus.start()
    for pins in (0xFFFF, 0, 0x5555, 0xAAAA, 0x0FF0):
        spent = []
        for bus in (factory, rebuilt):
            started = []
            inner = bus.mmio

            def mmio(address, width, write, value, bus=bus, inner=inner, started=started):
                if write and address == COUNT:
                    started.append(bus.cpu.steps)
                return inner(address, width, write, value)

            bus.cpu.set_mmio(mmio)
            bus.pins = [pins] * 3
            before = bus.cpu.steps
            reply = bus.transaction()
            bus.cpu.set_mmio(inner)
            require(len(started) == 1, "One transfer for a poll")
            spent.append((started[0] - before, reply))
        (limit, expected), (taken, reply) = spent
        require(reply == expected, f"Report for pins {pins:#x}")
        require(20 * taken <= 21 * limit,
                f"Poll with pins {pins:#x} starts after {taken} instructions, factory {limit}")
        counts["poll time"] += 1
    return counts, factory.coverage()


def test_drivers(elf, app):
    factory, rebuilt = Bus(app=app), Bus(elf=elf)
    rng = random.Random(0x1E016EE)
    counts = Counter()
    for name in ("gpio_input", "gpio_direction", "gpio_set_pull_up", "gpio_set_pull_down",
                 "gpio_set_die"):
        for pin, on in itertools.product(range(63), (0, 1)):
            initial = {a: rng.getrandbits(32) for a in REGISTERS}
            for bus in (factory, rebuilt):
                bus.io.clear()
                bus.regs = initial.copy()
                bus.call(name, pin, on)
            require(factory.io == rebuilt.io, f"{name}({pin}, {on}) I/O diverged")
            require(factory.regs == rebuilt.regs, f"{name}({pin}, {on}) state diverged")
            counts["GPIO"] += 1

    for device, role in ((0, 0xFF), (1, 1), (2, 0), (0xFFFFFFFF, 0xFF)):
        require(factory.call("spi_get_info_role", device) == rebuilt.call("spi_get_info_role", device) == role,
                f"SPI{device} board role")
        counts["SPI role"] += 1
    # Enabling an SPI port must retain the pending interrupt and the
    # transfer direction on all three ports.
    for device, pending, enable in itertools.product(range(3), (0, PENDING), (0, 1)):
        port = SPI + (device - 1) * 0x100
        name = "spi_enable" if enable else "spi_disable"
        for bus in (factory, rebuilt):
            bus.io.clear()
            bus.regs[port] = 0x3000 | pending | (1 - enable)
            bus.call(name, device)
            require(bus.regs[port] == (0x3000 | pending | enable), "SPI port enable")
        require(factory.io == rebuilt.io, "SPI enable access sequence")
        counts[name] += 1

    # An IRQ mask update leaves the pending bit untouched. Any nonzero
    # enable byte selects the enabled branch, even with bit zero clear.
    for device, pending, enable in itertools.product(range(3), (0, PENDING), (0, 1, 2, 255)):
        port = SPI + (device - 1) * 0x100
        prior = rng.getrandbits(13) | pending | (0 if enable else ENABLE_IRQ)
        for bus in (factory, rebuilt):
            bus.io.clear()
            bus.regs[port] = prior
            bus.call("spi_set_ie", device, enable)
            expected = prior ^ ENABLE_IRQ
            require(bus.regs[port] == expected, "SPI interrupt mask")
            status = bus.call("spi_get_pending", device)
            require(status == bool(pending), "SPI pending bit")
        require(factory.io == rebuilt.io, "SPI IRQ access sequence")
        counts["SPI IRQ control"] += 1

    # Exercise the whole pin namespace, including the RTC gap, USB pair
    # and the no-pin sentinel. Only direction 1 requests input.
    for pin, direction in itertools.product((*range(63), 255), (0, 1, 2, 255)):
        for bus in (factory, rebuilt):
            bus.io.clear()
            bus.call("spi_io_port_init", pin, direction)
        require(factory.io == rebuilt.io and factory.regs == rebuilt.regs,
                f"SPI pin {pin} direction {direction}")
        if 56 <= pin < 61 or pin == 255:
            require(not factory.io, f"SPI touched an unmapped pin {pin}")
        counts["SPI pin"] += 1

    for device, rate in itertools.product((1, 2), (0, 1, 5999999, 6000000, 7999999, 8000000,
                                                   12000000, 24000000, 48000000, 96000000)):
        regs = {a: rng.getrandbits(32) for a in REGISTERS}
        for name, args in (("spi_open", (device,)), ("spi_set_baud", (device, 3000000))):
            values = []
            for bus in (factory, rebuilt):
                bus.regs = regs.copy()
                bus.io.clear()
                bus.write(CLOCKS, "III", 96000000, rate, 24000000)
                values.append(bus.call(name, *args))
            require(values[0] == values[1], f"{name}({device}) LSB {rate}: {values}")
            require(factory.io == rebuilt.io, f"{name}({device}) LSB {rate}: "
                    f"{factory.io[:24]} != {rebuilt.io[:24]}")
            require(factory.regs == rebuilt.regs, f"{name}({device}) SPI registers")
            counts[name] += 1
    for depth in (0, 1, 2, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF):
        for enable in (0, 0x100, 0x200, 0x300):
            for bus in (factory, rebuilt):
                bus.cpu.set_reg("icfg", enable)
                bus.write(LOCK_DEPTH, "I", depth)
            for name in ("local_irq_disable",) * 2 + ("local_irq_enable",) * 2:
                factory.call(name)
                rebuilt.call(name)
                require(factory.read(LOCK_DEPTH, "I") == rebuilt.read(LOCK_DEPTH, "I"),
                        "IRQ depth")
                require(factory.cpu.get_reg("icfg") == rebuilt.cpu.get_reg("icfg"), "IRQ mask")
            counts["nested IRQ masks"] += 1
    for line, priority in itertools.product(range(64), range(8)):
        initial = rng.getrandbits(32)
        slot = IRQ_CONTROL + line // 8 * 4
        handler = 0x1E01234 + line * 2  # Any code address. No interrupt is raised.
        for bus in (factory, rebuilt):
            bus.io.clear()
            bus.regs[slot] = initial
            bus.write(LOCK_DEPTH, "I", line % 2)
            bus.cpu.poke(VECTORS, bytes(256))
            bus.call("request_irq", line, priority, handler, 0)
            require(bus.read(VECTORS + line * 4, "I") == (handler,), "Vector not installed")
            require(bus.read(LOCK_DEPTH, "I") == (line % 2,), "Unbalanced IRQ registration")
        require(factory.io == rebuilt.io, f"IRQ {line}, priority {priority}")
        require(factory.cpu.peek(VECTORS, 256) == rebuilt.cpu.peek(VECTORS, 256),
                f"Vector table mismatch for IRQ {line}")
        counts["IRQ setup"] += 1

    # SPI0 is reserved for the flash driver. Its board route is absent.
    # Misaligned DMA and invalid device indices enter the same fatal path.
    for name, args in (("spi_open", (0,)), ("spi_enable", (3,)), ("spi_disable", (3,)),
                       ("spi_dma_set_addr_for_isr", (1, at("main_rx", "command"), 32, 0))):
        for machine in (factory, rebuilt):
            machine.cpu.set_reg("icfg", 0x300)
            machine.write(LOCK_DEPTH, "I", 0)
            machine.io.clear()
            try:
                machine.call(name, *args, budget=256)
            except AssertionError as error:
                if not str(error).startswith("Execution budget exhausted"):
                    raise
            else:
                raise AssertionError("SPI assertion returned")
            wait = machine.cpu.pc
            require(machine.run(1) == 1 and machine.cpu.pc == wait, "Missing fault wait")
            require(machine.read(LOCK_DEPTH, "I") == (1,), "Missing interrupt lock")
            require(not machine.cpu.get_reg("icfg") & 0x200, "Interrupts still enabled")
            require(not machine.io, "SPI side effect before assertion")
        counts["SPI assertions"] += 1

    # The production board rejects SPI0, uses B on SPI1 and A on SPI2.
    # Supply the alternative groups at the same board selection boundary.
    # Keep the actual mux table, pin setup and clock dividers in both images.
    def alternate_group(device, *_):
        require(device in (0, 1, 2), "Unexpected SPI route")
        return ord("B" if device == 2 else "A")

    for bus in (factory, rebuilt):
        bus.hook("spi_get_info_port", alternate_group)
        bus.write(LOCK_DEPTH, "I", 0)
        bus.cpu.set_reg("icfg", 0x300)
        bus.write(CLOCKS, "III", 96000000, 48000000, 24000000)
    for initial in (0, 0xFFFFFFFF):
        for bus in (factory, rebuilt):
            bus.regs[0x1E5118] = initial
            bus.io.clear()
            require(bus.call("spi_open", 0) == 0, "SPI0 alternative board route")
            require(bus.regs[0x1E5118] == initial & ~(3 << 16), "SPI0 group A")
        require(factory.io == rebuilt.io and factory.regs == rebuilt.regs, "SPI0 flash pad trace")
        counts["SPI0 alternate group"] += 1

        for bus in (factory, rebuilt):
            bus.regs[0x1E511C] = initial
            bus.io.clear()
            require(bus.call("spi_open", 1) == 0, "SPI1 alternate route")
            require(bus.regs[0x1E511C] == initial & ~(1 << 4), "SPI1 group A")
        require(factory.io == rebuilt.io and factory.regs == rebuilt.regs, "SPI1 pad trace")
        counts["SPI1 alternate group"] += 1

        for bus in (factory, rebuilt):
            bus.regs[0x1E5100] = initial
            bus.io.clear()
            require(bus.call("spi_open", 2) == 0, "SPI2 alternate route")
            require(bus.regs[0x1E5100] == (initial | 0xE00) & ~12, "USB pad direction")
        require(factory.io == rebuilt.io and factory.regs == rebuilt.regs, "SPI2 USB pad trace")
        counts["SPI2 alternate group"] += 1
    return counts, factory.coverage()
