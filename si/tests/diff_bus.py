"""Run matched pin changes, partial clocks and interrupt pulses through both SPI stacks."""

import itertools
import random
from collections import Counter

from board import BOARD, CONTROLLER, RX, packet
from bus import (BUS_POINTERS, CLOCKS, DMA_IRQ, EDGE, ENABLE_IRQ, PENDING, PHASE, PORT_IRQ,
                 REGISTERS, SPI, Bus)
from diff_kernel import KernelPair
from dongle_start import SERVICES, run_stage
from machine import IRQ_CONTROL, VECTORS, require


class TransferBus(Bus):
    ordered_windows = ((BOARD - 8, 124), (RX - 8, 80), (CONTROLLER, 6712))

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

        self.hook(self.symbols.get("controller_wait_ready", SERVICES["controller_wait_ready"]), ready)
        run_stage(self, self.startup_image, "controller_launch", "mapping_validate")
        require(self.events == [("ready",), ("delay", 2)]*retries + [("ready",)],
                "Controller readiness polls and retry delays")
        require(self.io and self.read(CONTROLLER+376, "B") == (1,), "SPI enabled after readiness")


def compare(elf, app):
    # Interrupt entry needs a flat vector table. Verify the complete table
    # after each transfer and trace reads and writes to all callback slots.
    pair = KernelPair(elf, app, (*TransferBus.ordered_windows, (VECTORS, 256)), TransferBus)
    for field, symbol, original in BUS_POINTERS:
        pair.bind_pointer(field, original, symbol)
    rng = random.Random(0x1E0413A)

    def check(label, run, *, phase=0, gates=31, initial=None, retries=None):
        regs = {a: rng.getrandbits(32) for a in sorted(REGISTERS)}
        regs[SPI] &= 0x3FFF
        pins = [rng.getrandbits(16) for _ in range(3)]
        state = [(addr, rng.randbytes(size)) for addr, size in
                 ((BOARD - 8, 124), (RX - 8, 80), (CONTROLLER, 5008))]
        statuses = []
        for bus in pair.both:
            bus.io.clear()
            bus.regs = regs.copy()
            bus.pins = pins.copy()
            for addr, data in state:
                bus.cpu.poke(addr, data)
            bus.write(PHASE, "I", phase)
            if retries is None:
                bus.start()
            else:
                bus.wait_for_controller(retries)
            # No other callbacks for the chunk ports are installed here.
            bus.write(BOARD + 60, "8I", *([0] * 8))
            for bit, offset in enumerate((260, 264, 276, 372)):
                if not gates & (1 << bit):
                    bus.write(CONTROLLER + offset, "I", 0)
            bus.write(CONTROLLER + 380, "B", int(bool(gates & 16)))
            if initial:
                bus.cpu.poke(RX, initial)
            result = run(bus)
            statuses.append((result, bus.regs, bus.io, bus.events, bus.remaining))
        left, right = statuses
        for field, actual, expected in zip(("result", "registers", "I/O", "events", "DMA"),
                                           right, left, strict=True):
            if actual != expected:
                where = f"{label} {pair.counts[label]} phase {phase} gates {gates}, {field}"
                if isinstance(actual, list):
                    at = next((i for i, (a, b) in enumerate(zip(actual, expected)) if a != b),
                              min(len(actual), len(expected)))
                    actual, expected = actual[at:at+1], expected[at:at+1]
                    where += f" at index {at}"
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
                bus.write(CONTROLLER + 376, "B", enabled)
                bus.write(CONTROLLER + 380, "B", both)

            bus.hook(bus.symbols.get("bus_select", 0x1E0413A), select)
            bus.write(CONTROLLER + 376, "B", not enabled)
            bus.write(CONTROLLER + 380, "B", not both)
            before = (bus.regs[EDGE] & ~1) | active
            bus.regs[EDGE] = before
            bus.irq(PORT_IRQ)
            require(bus.regs[EDGE] == before ^ bool(enabled and both), "Rearm after callback")

        check("port IRQ after selection", rearm)
    for retries in (0, 1, 3):
        check("bus readiness", lambda bus: None, retries=retries)
    return pair.results()


def compare_drivers(elf, app):
    factory, rebuilt = Bus(app=app), Bus(elf=elf)
    rng = random.Random(0x1E016EE)
    counts = Counter()
    pins = {
        "gpio_input": 0x1E01706,
        "gpio_direction": 0x1E027AA,
        "gpio_pullup": 0x1E0175C,
        "gpio_pulldown": 0x1E017AE,
        "gpio_digital": 0x1E01800,
    }
    for name, pc in pins.items():
        for pin, on in itertools.product(range(63), (0, 1)):
            initial = {a: rng.getrandbits(32) for a in REGISTERS}
            for bus, entry in ((factory, pc), (rebuilt, name)):
                bus.io.clear()
                bus.regs = initial.copy()
                bus.call(entry, pin, on)
            require(factory.io == rebuilt.io, f"{name}({pin}, {on}) I/O diverged")
            require(factory.regs == rebuilt.regs, f"{name}({pin}, {on}) state diverged")
            counts["GPIO"] += 1

    for device, role in enumerate((0xFF, 1, 0)):
        require(factory.call(0x1E02794, device) == rebuilt.call("spi_role", device) == role,
                f"SPI{device} board role")
        counts["SPI role"] += 1
    # Enabling an SPI port must retain the pending interrupt and the
    # transfer direction on all three ports.
    for device, pending, enable in itertools.product(range(3), (0, PENDING), (0, 1)):
        port = SPI + (device - 1) * 0x100
        name, entry = ("spi_enable", 0x1E03E22) if enable else ("spi_disable", 0x1E03164)
        for bus in (factory, rebuilt):
            bus.io.clear()
            bus.regs[port] = 0x3000 | pending | (1 - enable)
            bus.call(bus.symbols.get(name, entry), device)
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
            bus.call(bus.symbols.get("spi_interrupt", 0x1E03142), device, enable)
            expected = prior ^ ENABLE_IRQ
            require(bus.regs[port] == expected, "SPI interrupt mask")
            status = bus.call(bus.symbols.get("spi_pending", 0x1E041B2), device)
            require(status == bool(pending), "SPI pending bit")
        require(factory.io == rebuilt.io, "SPI IRQ access sequence")
        counts["SPI IRQ control"] += 1

    # Exercise the whole pin namespace, including the RTC gap, USB pair
    # and the no-pin sentinel. Only direction 1 requests input.
    for pin, direction in itertools.product((*range(63), 255), (0, 1, 2, 255)):
        for bus, entry in ((factory, 0x1E027F4), (rebuilt, "spi_pin")):
            bus.io.clear()
            bus.call(entry, pin, direction)
        require(factory.io == rebuilt.io and factory.regs == rebuilt.regs,
                f"SPI pin {pin} direction {direction}")
        if 56 <= pin < 61 or pin == 255:
            require(not factory.io, f"SPI touched an unmapped pin {pin}")
        counts["SPI pin"] += 1

    for device, rate in itertools.product((1, 2), (0, 1, 5999999, 6000000, 7999999, 8000000,
                                                   12000000, 24000000, 48000000, 96000000)):
        regs = {a: rng.getrandbits(32) for a in REGISTERS}
        for name, pc, args in (("spi_open", 0x1E028D0, (device,)),
                               ("spi_set_rate", 0x1E02820, (device, 3000000))):
            values = []
            for bus, entry in ((factory, pc), (rebuilt, name)):
                bus.regs = regs.copy()
                bus.io.clear()
                bus.write(CLOCKS, "III", 96000000, rate, 24000000)
                values.append(bus.call(entry, *args))
            require(values[0] == values[1], f"{name}({device}) LSB {rate}: {values}")
            require(factory.io == rebuilt.io, f"{name}({device}) LSB {rate}: "
                    f"{factory.io[:24]} != {rebuilt.io[:24]}")
            require(factory.regs == rebuilt.regs, f"{name}({device}) SPI registers")
            counts[name] += 1
    for depth in (0, 1, 2, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF):
        for enable in (0, 0x100, 0x200, 0x300):
            for bus in (factory, rebuilt):
                bus.cpu.set_reg("icfg", enable)
                bus.write(0x11964, "I", depth)
            for name, pc in (("interrupt_lock", 0xD5E), ("interrupt_lock", 0xD5E),
                             ("interrupt_unlock", 0xD70), ("interrupt_unlock", 0xD70)):
                factory.call(pc)
                rebuilt.call(name)
                require(factory.read(0x11964, "I") == rebuilt.read(0x11964, "I"), "IRQ depth")
                require(factory.cpu.get_reg("icfg") == rebuilt.cpu.get_reg("icfg"), "IRQ mask")
            counts["nested IRQ masks"] += 1
    for line, priority in itertools.product(range(64), range(8)):
        initial = rng.getrandbits(32)
        slot = IRQ_CONTROL + line // 8 * 4
        handler = 0x1E01234 + line * 2
        for bus, entry in ((factory, 0x1E299D2), (rebuilt, "interrupt_register")):
            bus.io.clear()
            bus.regs[slot] = initial
            bus.write(0x11964, "I", line % 2)
            bus.cpu.poke(VECTORS, bytes(256))
            bus.call(entry, line, priority, handler)
            require(bus.read(VECTORS + line * 4, "I") == (handler,), "Vector not installed")
            require(bus.read(0x11964, "I") == (line % 2,), "Unbalanced IRQ registration")
        require(factory.io == rebuilt.io, f"IRQ {line}, priority {priority}")
        require(factory.cpu.peek(VECTORS, 256) == rebuilt.cpu.peek(VECTORS, 256),
                f"Vector table mismatch for IRQ {line}")
        counts["IRQ setup"] += 1

    # SPI0 is reserved for the flash driver. Its board route is absent.
    # Misaligned DMA and invalid device indices enter the same fatal path.
    for name, pc, args in (("spi_open", 0x1E028D0, (0,)),
                           ("spi_enable", 0x1E03E22, (3,)),
                           ("spi_dma", 0x1E03E38, (1, RX + 2, 32, 0))):
        for machine, entry in ((factory, pc), (rebuilt, name)):
            machine.cpu.set_reg("icfg", 0x300)
            machine.write(0x11964, "I", 0)
            machine.io.clear()
            try:
                machine.call(entry, *args, budget=256)
            except AssertionError as error:
                if not str(error).startswith("Execution budget exhausted"):
                    raise
            else:
                raise AssertionError("SPI assertion returned")
            wait = machine.cpu.pc
            require(machine.run(1) == 1 and machine.cpu.pc == wait, "Missing fault wait")
            require(machine.read(0x11964, "I") == (1,), "Missing interrupt lock")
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
        bus.hook(bus.symbols.get("spi_group", 0x1E0275C), alternate_group)
        bus.write(0x11964, "I", 0)
        bus.cpu.set_reg("icfg", 0x300)
        bus.write(CLOCKS, "III", 96000000, 48000000, 24000000)
    for initial in (0, 0xFFFFFFFF):
        for bus, entry in ((factory, 0x1E028D0), (rebuilt, "spi_open")):
            bus.regs[0x1E5118] = initial
            bus.io.clear()
            require(bus.call(entry, 0) == 0, "SPI0 alternative board route")
            require(bus.regs[0x1E5118] == initial & ~(3 << 16), "SPI0 group A")
        require(factory.io == rebuilt.io and factory.regs == rebuilt.regs, "SPI0 flash pad trace")
        counts["SPI0 alternate group"] += 1

        for bus, entry in ((factory, 0x1E028D0), (rebuilt, "spi_open")):
            bus.regs[0x1E511C] = initial
            bus.io.clear()
            require(bus.call(entry, 1) == 0, "SPI1 alternate route")
            require(bus.regs[0x1E511C] == initial & ~(1 << 4), "SPI1 group A")
        require(factory.io == rebuilt.io and factory.regs == rebuilt.regs, "SPI1 pad trace")
        counts["SPI1 alternate group"] += 1

        for bus, entry in ((factory, 0x1E028D0), (rebuilt, "spi_open")):
            bus.regs[0x1E5100] = initial
            bus.io.clear()
            require(bus.call(entry, 2) == 0, "SPI2 alternate route")
            require(bus.regs[0x1E5100] == (initial | 0xE00) & ~12, "USB pad direction")
        require(factory.io == rebuilt.io and factory.regs == rebuilt.regs, "SPI2 USB pad trace")
        counts["SPI2 alternate group"] += 1
    return counts, factory.coverage()
