"""Bounded PI32v2 calls. The ELF and factory application never share memory."""

import hashlib
import os
import struct
from functools import lru_cache
from io import BytesIO
from pathlib import Path

from elftools.elf.elffile import ELFFile
from pi32v2_emu import BREAK, IDLE, OK, Core

from addresses import UNUSED, UNUSED_SIZE, Address, image, reference_image, resolve
from state_arguments import STATE_ARGUMENTS

RAM_SIZE = 0x30000
# The core maps 16 regions. Watched windows leave one more than their number
# around them, and the rest are for the flash and what a test maps.
WATCHED_WINDOWS = 6
ELF = os.environ.get("SI_ELF", "out/si.elf")
FLASH = 0x1E000C0
DATA = 0x1E2F288
DATA_SIZE = 0x6194
APPLICATION_SHA = "a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c"
RETURN = 0x1DFFFFE
STACK = 0x2B000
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
    for symbol in program.get_section_by_name(".symtab").iter_symbols():
        if not symbol.name or symbol["st_shndx"] == "SHN_UNDEF":
            continue
        symbols[symbol.name] = symbol["st_value"]
    # Reserve flash for the load image of the RAM segments as well.
    end = max(high, symbols["__ram_load"] + symbols["__ram_size"])
    require(end <= 0x2000000, "Invalid PI32v2 RAM load bounds")
    return end, contents, symbols


class Machine:
    """Model mask ROM and stop before every unimplemented service."""

    call_stack = STACK
    # RAM windows whose accesses a test wants to see, in watch.events.
    watched = ()
    watch = None
    stack_trace = None
    # How often each of these functions was called, by its address.
    counted = None

    def __init__(self, *, elf=None, app=None, names=None):
        """Run the code of an ELF or of a flat application. The ELF names has
        the symbols of the latter, unless it is the factory application."""
        require((elf is None) != (app is None), "Select exactly one code provider")
        self.factory = app is not None and names is None and is_factory(app)
        names = elf or names
        self.image = reference_image() if self.factory else image(names) if names else None
        self.symbols = dict(self.image.symbols) if self.image else {}
        self.ram_size = DATA_SIZE if self.factory or not names else self.symbols["__ram_size"]
        if self.watched:
            from watched_ram import WatchedCore
            c = self.cpu = self.watch = WatchedCore(self.watched_words())
        else:
            c = self.cpu = Core()
            c.map(0, 0x30000)
        # Calls wrap on the 25-bit instruction bus. Normalize negative
        # displacements into flash before a call can save a sign-extended
        # return address. The positive RAM alias shares storage with RAM.
        c.code_alias(0xFFE00000, 0x200000, 0x1E00000)
        if self.watch is None:
            c.alias(0x2000000, 0)
        self.flash_code_end = self.symbols["__ram_load"] if names else DATA
        self.hooks = {}
        self.call_observers = {}
        self.visited = set()
        self.events = []
        self.abandoned = False
        self.tracing = app is not None
        if app is not None:
            c.map(FLASH, len(app), writable=False)
            c.poke(FLASH, app)
            # The RAM image is the tail of the application.
            c.poke(0, app[-self.ram_size:])
        else:
            high, contents, _ = load_elf(Path(elf).read_bytes())
            # Fetch regions consist of halfwords. A trailing string may end on an odd byte.
            c.map(FLASH, (high - FLASH + 1) & ~1, writable=False)
            for address, data in contents:
                c.poke(address, data)
        if self.image and not self.image.is_reference:
            c.map(UNUSED, UNUSED_SIZE)
        c.add_breakpoint(RETURN)
        c.set_mmio(self.mmio)
        self.hook(MEMCPY, self.copy)
        self.hook(MEMCMP, self.compare)
        self.hook(MEMSET, self.fill)
        self.hook(STRCMP, self.strcmp)
        self.hook(STRLEN, self.strlen)

    def watched_words(self):
        """The watched windows in this image, in whole words. If they are too
        many for the core, the nearest neighbours become one window."""
        windows = []
        for address, length in self.watched:
            for start, size in self.spans(address, length):
                start, end = start & ~3, (start + size + 3) & ~3
                if start < RAM_SIZE:
                    windows.append((start, end))
        merged = []
        for start, end in sorted(windows):
            if merged and start <= merged[-1][1]:
                merged[-1][1] = max(end, merged[-1][1])
            else:
                merged.append([start, end])
        while len(merged) > WATCHED_WINDOWS:
            i = min(range(1, len(merged)), key=lambda i: merged[i][0] - merged[i - 1][1])
            merged[i - 1:i + 1] = [[merged[i - 1][0], merged[i][1]]]
        return [(start, end - start) for start, end in merged]

    @property
    def irq_stack_top(self):
        return self.symbols["__irq_stack_top"]

    def at(self, address):
        """What an Address, or the name of a symbol, is in this image."""
        if isinstance(address, str):
            return self.symbols[address]
        return resolve(address, self.image)

    def origin(self, address):
        """Where the factory image has the state that is at address here."""
        if self.image is None or self.image.is_reference:
            return address
        return self.image.origin(address)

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

    def count_calls(self, *functions):
        self.counted = {self.at(name) & 0x1FFFFFF: 0 for name in functions}

    def take_calls(self):
        """The calls of the counted functions since this was last asked."""
        counts = tuple(self.counted.values())
        self.counted = dict.fromkeys(self.counted, 0)
        return counts

    def hook(self, address, callback):
        """Replace a function. One that takes state in this image gives the
        callback the arguments that both images pass."""
        if not self.factory and address in STATE_ARGUMENTS:
            function, shared = address, callback

            def callback(*registers):
                return shared(*self.arguments(function, len(registers)))
        address = self.at(address)
        require(address not in self.call_observers, f"Conflicting hook at {address:#x}")
        self.hooks[address] = callback
        self.cpu.add_breakpoint(address)
        if address < 0x200000:
            self.hooks[address + 0x2000000] = callback
            self.cpu.add_breakpoint(address + 0x2000000)

    def mmio(self, address, width, write, value):
        raise AssertionError(f"Unexpected I/O at {address:#x} width {width} write {write}")

    def spans(self, address, size):
        """The memory that an address and a size stand for, in pieces."""
        if type(address) is Address:
            yield from self.image.spans(address, size)
        else:
            yield address, size

    def load(self, address, size):
        data = b"".join(self.cpu.peek(a, n) for a, n in self.spans(address, size))
        return self.image.blank(address, data) if self.image else data

    def text(self, address):
        """A short string of the image, without its terminator."""
        return self.load(address, 16).split(b"\0")[0]

    def store(self, address, data):
        for a, n in self.spans(address, len(data)):
            self.cpu.poke(a, data[:n])
            data = data[n:]

    def copy(self, dst, src, size, _):
        require(size <= 0x30000, "Unbounded copy")
        if size:
            data = self.load(src, size)
            if self.watch is not None:
                self.watch.transfer("memcpy source", src, data)
                self.watch.transfer("memcpy destination", dst, data)
            self.store(dst, data)
        return dst

    def fill(self, dst, value, size, _):
        require(size <= 0x30000, "Unbounded fill")
        if size:
            data = bytes([value & 255]) * size
            if self.watch is not None:
                self.watch.transfer("memset", dst, data)
            self.store(dst, data)
        return dst

    def compare(self, left, right, size, _):
        require(size <= 0x30000, "Unbounded compare")
        if not size:
            return 0
        a, b = self.load(left, size), self.load(right, size)
        if self.watch is not None:
            self.watch.transfer("memcmp left", left, a)
            self.watch.transfer("memcmp right", right, b)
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
        for entry in self.counted or ():
            # Code in flash calls RAM through its alias.
            self.counted[entry] += pcs.count(entry) + pcs.count(entry + 0x2000000)
        if self.tracing:
            self.visited.update(pc - 0x2000000 if 0x2000000 <= pc < 0x2030000 else pc
                                for pc in pcs)
        return n

    def coverage(self):
        # RAM code is stored at the tail of the application. Do not count
        # aliases, calls handled by Python, inline tables or whole functions.
        offsets = set()
        for pc in self.visited:
            if FLASH <= pc < self.flash_code_end:
                file_offset = pc - FLASH
            elif 0 <= pc < self.ram_size:
                file_offset = self.flash_code_end - FLASH + pc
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
        c.set_reg("ssp", self.irq_stack_top)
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
            require(c.get_reg("icfg") == 0x300 and c.get_reg("ssp") == self.irq_stack_top,
                    f"IRQ {line} did not restore its stack or interrupt mask")
            require(before == (c.r, c.get_reg("rets"), c.get_reg("psr")),
                    f"IRQ {line} corrupted the interrupted registers")

    def run(self, count):
        c = self.cpu
        if self.tracing or self.counted or self.stack_trace is not None:
            return self.record(c.run_raw_trace(count))
        return c.run(count)

    def call(self, function, *args, budget=5000):
        c = self.cpu
        start = self.at(function)
        args = [resolve(value, self.image) for value in args]
        # The tagged functions omit the SDK's always-null task argument.
        if self.factory and function in ("task_create", "os_task_create", "xTaskCreate"):
            slot = 3 if function == "xTaskCreate" else 1
            require(args.pop(slot) == 0, "Factory tasks have no argument")
        if self.factory and function == "norflash_open":
            name, device, arg = args
            require(name == 0 and arg == 0, "Factory NOR open has no name or context")
            args = [device]
        # The original event service always registered every type with no context.
        if self.factory and function == "register_sys_event_handler":
            mask, priority, context, callback = args
            require(mask == 255 and context == 0, "Factory listener arguments")
            args = [priority, callback]
        if not self.factory:
            args[:0] = (self.at(value) for value in STATE_ARGUMENTS.get(function, ()))
        c.pc = start
        c.set_reg("sp", self.call_stack)
        c.set_reg("rets", RETURN)
        # PI32v2 passes the first four word arguments in registers.
        if len(args) > 4:
            self.write(self.call_stack, "I" * (len(args) - 4), *args[4:])
        for i, value in enumerate(args[:4]):
            c.set_reg(i, value)
        self.events.clear()
        self.terminated = self.abandoned = False
        return self.resume(start, budget)

    def arguments(self, function, count):
        """The first arguments of a call that is about to start, without the
        state that only this image passes."""
        skip = 0 if self.factory else len(STATE_ARGUMENTS.get(function, ()))
        stack = self.cpu.get_reg("sp")
        return tuple(self.cpu.r[i] if i < 4 else self.read(stack + 4*(i-4), "I")[0]
                     for i in range(skip, skip + count))

    def abandon(self):
        """Leave a function that never returns from the hook that is running."""
        self.abandoned = True
        self.cpu.set_reg("rets", RETURN)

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
                self.stack_trace.enter(self, args)
            result = self.hooks[c.pc](*args)
            if result is not None:
                c.set_reg(0, result)
            c.pc = c.get_reg("rets")
        if not self.terminated and not self.abandoned:
            require(c.get_reg("sp") == self.call_stack, f"Stack imbalance calling {start:#x}")
        return c.get_reg(0)
