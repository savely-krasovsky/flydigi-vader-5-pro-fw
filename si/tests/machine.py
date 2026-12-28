"""Bounded PI32v2 calls. The ELF and factory application never share memory."""

import hashlib
import os
import struct
from functools import lru_cache
from io import BytesIO
from pathlib import Path

from elftools.elf.elffile import ELFFile
from pi32v2_emu import BREAK, IDLE, OK, Core

from addresses import image, reference_image, resolve

ELF = os.environ.get("SI_ELF", "out/component.elf")
FLASH = 0x1E000C0
DATA = 0x1E2F288
DATA_SIZE = 0x6194
APPLICATION_SHA = "a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c"
RETURN = 0x1DFFFFE
STACK = 0x2B000
IRQ_STACK = 0x69B0
VECTORS = 0x2BF00
IRQ_CONTROL = 0x10F100
MEMCPY = 0x1127A8
MEMCMP = 0x1127B0
MEMSET = 0x1127B4
STRCMP = 0x1127B8
STRLEN = 0x1127C0


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def reference(path):
    data = Path(path).read_bytes()
    require(is_factory(data), "Wrong SI application")
    return data


@lru_cache(maxsize=4)
def is_factory(data):
    return hashlib.sha256(data).hexdigest() == APPLICATION_SHA


@lru_cache(maxsize=2)
def load_elf(data):
    """Decode each build once. Only immutable load bytes enter a new CPU."""
    program = ELFFile(BytesIO(data))
    sections = [s for s in program.iter_sections() if s["sh_flags"] & 2 and s["sh_size"]]
    high = max(s["sh_addr"] + s["sh_size"] for s in sections)
    require(FLASH < high <= 0x2000000, "Invalid PI32v2 flash bounds")
    contents = tuple((s["sh_addr"], s.data()) for s in sections if s["sh_type"] != "SHT_NOBITS")
    symbols = {}
    absolute = {}
    for symbol in program.get_section_by_name(".symtab").iter_symbols():
        if not symbol.name or symbol["st_shndx"] == "SHN_UNDEF":
            continue
        address = symbol["st_value"]
        symbols[symbol.name] = address
        if symbol["st_shndx"] == "SHN_ABS" and symbol.name != "__flash_start":
            absolute[address] = symbol.name
    # The debug limit at __ram_load is a boundary, even for a program
    # shorter than the factory one. Component imports still refer to stock.
    ram_load = symbols["__ram_load"]
    imports = {pc: name for pc, name in absolute.items() if FLASH <= pc < (ram_load or DATA)}
    # Reserve flash for the load image of the RAM segments as well.
    end = max(high, ram_load + symbols["__ram_size"])
    require(end <= 0x2000000, "Invalid PI32v2 RAM load bounds")
    return end, contents, symbols, imports


class Machine:
    """Model mask ROM and stop before every unimplemented service."""

    call_stack = STACK
    ordered_windows = ()
    ram_order = None
    stack_trace = None

    def __init__(self, *, elf=None, app=None, names=None):
        """Run the code of an ELF or of a flat application. The ELF names has
        the symbols of the latter, unless it is the factory application."""
        require((elf is None) != (app is None), "Select exactly one code provider")
        self.factory = app is not None and names is None and is_factory(app)
        names = elf or names
        self.image = reference_image() if self.factory else image(names) if names else None
        self.symbols = dict(self.image.symbols) if self.image else {}
        if self.ordered_windows and os.environ.get("SI_RAM_ORDER") == "1":
            from ram_order import OrderedCore
            windows = [(self.at(start), length) for start, length in self.ordered_windows]
            c = self.cpu = self.ram_order = OrderedCore(windows)
        else:
            c = self.cpu = Core()
            c.map(0, 0x30000)
        # Calls wrap on the 25-bit instruction bus. Normalize negative
        # displacements into flash before a call can save a sign-extended
        # return address. The positive RAM alias shares storage with RAM.
        c.code_alias(0xFFE00000, 0x200000, 0x1E00000)
        if self.ram_order is None:
            c.alias(0x2000000, 0)
        self.flash_code_end = DATA
        self.imports = {}
        self.hooks = {}
        self.call_observers = {}
        self.visited = set()
        self.events = []
        self.tracing = app is not None
        if app is not None:
            c.map(FLASH, len(app), writable=False)
            c.poke(FLASH, app)
            # The BR23 RAM copy occupies the tail even if development code grows.
            c.poke(0, app[-DATA_SIZE:])
        else:
            high, contents, symbols, self.imports = load_elf(Path(elf).read_bytes())
            # Fetch regions consist of halfwords. A trailing string may end on an odd byte.
            c.map(FLASH, (high - FLASH + 1) & ~1, writable=False)
            for address, data in contents:
                c.poke(address, data)
            self.flash_code_end = symbols["__ram_load"] or high
        # The independent links carry the cfg_tool relocation switch.
        # The component link has a separate code area and no reset copy.
        self.relocated = not self.factory and ("__relocate_cfg" in self.symbols or
                                               self.symbols.get("__ram_load") == 0)
        c.add_breakpoint(RETURN)
        c.set_mmio(self.mmio)
        self.hook(MEMCPY, self.copy)
        self.hook(MEMCMP, self.compare)
        self.hook(MEMSET, self.fill)
        self.hook(STRCMP, self.strcmp)
        self.hook(STRLEN, self.strlen)

    def at(self, address):
        """What an Address, or the name of a symbol, is in this image."""
        if isinstance(address, str):
            return self.symbols[address]
        return resolve(address, self.image)

    def missing_import(self, address):
        raise AssertionError(f"Unimplemented service {self.imports[address]} at {address:#x}")

    def observe_call(self, address, callback):
        """Sample the four argument registers before executing the real entry."""
        address = self.at(address)
        if 0x2000000 <= address < 0x2200000:
            address -= 0x2000000
        entries = (address, address+0x2000000) if address < 0x200000 else (address,)
        for entry in entries:
            require(entry != RETURN and entry not in self.hooks and
                    entry not in self.call_observers, f"Conflicting call observer at {entry:#x}")
        for entry in entries:
            self.call_observers[entry] = callback
            self.cpu.add_breakpoint(entry)

    def hook(self, address, callback):
        address = self.at(address)
        require(address not in self.call_observers, f"Conflicting hook at {address:#x}")
        self.hooks[address] = callback
        self.cpu.add_breakpoint(address)
        if address < 0x200000:
            self.hooks[address + 0x2000000] = callback
            self.cpu.add_breakpoint(address + 0x2000000)

    def mmio(self, address, width, write, value):
        raise AssertionError(f"Unexpected I/O at {address:#x} width {width} write {write}")

    def load(self, address, size):
        return self.cpu.peek(resolve(address, self.image), size)

    def store(self, address, data):
        self.cpu.poke(resolve(address, self.image), data)

    def copy(self, dst, src, size, _):
        require(size <= 0x30000, "Unbounded copy")
        if size:
            data = self.load(src, size)
            if self.ram_order is not None:
                self.ram_order.transfer("memcpy source", src, data)
                self.ram_order.transfer("memcpy destination", dst, data)
            self.store(dst, data)
        return dst

    def fill(self, dst, value, size, _):
        require(size <= 0x30000, "Unbounded fill")
        if size:
            data = bytes([value & 255]) * size
            if self.ram_order is not None:
                self.ram_order.transfer("memset", dst, data)
            self.store(dst, data)
        return dst

    def compare(self, left, right, size, _):
        require(size <= 0x30000, "Unbounded compare")
        if not size:
            return 0
        a, b = self.load(left, size), self.load(right, size)
        if self.ram_order is not None:
            self.ram_order.transfer("memcmp left", left, a)
            self.ram_order.transfer("memcmp right", right, b)
        return next((x - y for x, y in zip(a, b) if x != y), 0)

    def strlen(self, address, *_):
        for n in range(1024):
            if not self.load(address+n, 1)[0]:
                return n
        raise AssertionError("Unterminated string at strlen")

    def strcmp(self, left, right, *_):
        for i in range(256):
            x, y = self.load(left + i, 1)[0], self.load(right + i, 1)[0]
            if not x or x != y:
                return x - y
        raise AssertionError("Unterminated name at strcmp")

    def write(self, address, fmt, *values):
        values = (resolve(value, self.image) for value in values)
        self.store(address, struct.pack("<" + fmt, *values))

    def read(self, address, fmt):
        layout = struct.Struct("<" + fmt)
        return layout.unpack(self.load(address, layout.size))

    def record(self, traced):
        n, rows = traced
        # Trace entries hold PC, sixteen general registers, SP, RETS and PSR.
        if self.stack_trace is not None:
            self.stack_trace.pointers.update(rows[17:n * 20:20])
        pcs = rows[0:n * 20:20]
        if self.tracing:
            self.visited.update(pc - 0x2000000 if 0x2000000 <= pc < 0x2030000 else pc
                                for pc in pcs)
        elif self.imports:
            # An absolute flash symbol declares a missing service. Check
            # executed PCs so an unhooked call cannot run through a zero
            # filled gap. The core has only 32 hardware breakpoints.
            unexpected = self.imports.keys() & pcs
            if unexpected:
                self.missing_import(min(unexpected))
        return n

    def coverage(self):
        # RAM code is stored at the tail of the application. Do not count
        # aliases, calls handled by Python, inline tables or whole functions.
        offsets = set()
        for pc in self.visited:
            if FLASH <= pc < DATA:
                file_offset = pc - FLASH
            elif 0 <= pc < DATA_SIZE:
                file_offset = DATA - FLASH + pc
            else:
                raise AssertionError(f"Executed outside the application at {pc:#x}")
            kind, size = self.cpu.decode(pc)
            require(kind and size, f"Cannot decode executed instruction at {pc:#x}")
            offsets.update(range(file_offset, file_offset + size))
        return offsets

    def interrupt(self, line, budget=5000):
        """Deliver a pulse via the interrupt controller and check the RTI frame."""
        c = self.cpu
        vectors = c.peek(VECTORS, 256)
        target, = self.read(VECTORS + 4 * line, "I")
        require(target, f"No installed handler for IRQ {line}")
        c.irq_setup(VECTORS, 60)
        c.set_reg("icfg", 0x300)
        c.set_reg("sp", self.call_stack)
        c.set_reg("ssp", IRQ_STACK)
        c.set_reg("rets", RETURN - 4)
        c.pc = RETURN
        before = (c.r, c.get_reg("rets"), c.get_reg("psr"))
        entries = c.get_reg("irq_entries")
        c.irq_line(line, 1)
        self.terminated = False
        self.run(1)
        c.irq_line(line, 0)
        require(c.status == OK and c.get_reg("irq_entries") == entries + 1,
                f"IRQ {line} entry failed: {c.error}")
        self.resume(target, budget - 1)
        if not self.terminated:
            require(c.peek(VECTORS, 256) == vectors, f"IRQ {line} altered the vectors")
            require(c.get_reg("icfg") == 0x300 and c.get_reg("ssp") == IRQ_STACK,
                    f"IRQ {line} did not restore its stack or interrupt mask")
            require(before == (c.r, c.get_reg("rets"), c.get_reg("psr")),
                    f"IRQ {line} corrupted the interrupted registers")

    def run(self, count):
        c = self.cpu
        if self.tracing or self.imports or self.stack_trace is not None:
            return self.record(c.run_raw_trace(count))
        return c.run(count)

    def call(self, function, *args, budget=5000):
        c = self.cpu
        start = self.at(function)
        args = [resolve(value, self.image) for value in args]
        c.pc = start
        if start in self.imports:
            self.missing_import(start)
        c.set_reg("sp", self.call_stack)
        c.set_reg("rets", RETURN)
        # PI32v2 passes the first four word arguments in registers.
        if len(args) > 4:
            self.write(self.call_stack, "I" * (len(args) - 4), *args[4:])
        for i, value in enumerate(args[:4]):
            c.set_reg(i, value)
        self.events.clear()
        self.terminated = False
        return self.resume(start, budget)

    def resume(self, start, budget, stops=(), *, allow_idle=False):
        c = self.cpu
        if self.call_observers:
            require(self.call_observers.keys().isdisjoint(stops), "Observer conflicts with stop")
        while c.pc != RETURN and not self.terminated:
            require(budget > 0, f"Execution budget exhausted at {c.pc:#x}")
            # An entry can also be the initial PC or the last branch
            # target of a run. The core skips its initial breakpoint.
            if c.pc in self.call_observers:
                self.call_observers[c.pc](*c.r[:4])
            n = min(1024, budget)
            ran = self.run(n)
            budget -= ran
            if c.mmio_error:
                raise c.mmio_error
            if self.terminated:
                c.set_limit(0)
                spin = c.pc
                require(c.status == OK and c.step() == 1 and c.pc == spin,
                        "Expected the reset wait loop")
                break
            if allow_idle and c.status == IDLE:
                return c.pc
            if c.status == OK:
                require(ran > 0, f"Execution stalled at {c.pc:#x}")
                # The core skips the initial breakpoint when resuming. If
                # the last instruction in a chunk jumped to a hook, handle
                # it here before the next run tries to fetch the target.
                if c.pc not in self.hooks and c.pc not in stops:
                    continue
            else:
                require(c.status == BREAK, f"{start:#x} stopped at {c.pc:#x}: {c.error}")
            if c.pc == RETURN:
                break
            if c.pc in stops:
                return c.pc
            if c.pc in self.call_observers:
                continue
            args = c.r[:4]
            if self.stack_trace is not None:
                self.stack_trace.enter(c, args)
            result = self.hooks[c.pc](*args)
            if result is not None:
                c.set_reg(0, result)
            c.pc = c.get_reg("rets")
        if not self.terminated:
            require(c.get_reg("sp") == self.call_stack, f"Stack imbalance calling {start:#x}")
        return c.get_reg(0)
