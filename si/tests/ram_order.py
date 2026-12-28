"""Compare PI32v2 data accesses to selected physical RAM windows."""

from itertools import zip_longest
from struct import pack_into, unpack_from

from pi32v2_emu import Core


RAM_SIZE = 0x30000
ALIAS = 0x2000000


def physical(address):
    return address - ALIAS if ALIAS <= address < ALIAS + RAM_SIZE else address


class PointerBindings:
    """Expected relocated words, indexed by field and by factory target."""

    def __init__(self):
        self.fields = {}

    def bind(self, field, original, linked):
        choices = self.fields.setdefault(physical(field), {})
        if choices.setdefault(original, linked) != linked:
            raise ValueError(f"Conflicting pointer at {field:#x} for {original:#x}")

    def expected(self, start, data):
        if not self.fields:
            return data
        start = physical(start)
        translated = None
        for field, choices in self.fields.items():
            offset = field - start
            if 0 <= offset <= len(data) - 4:
                target, = unpack_from("<I", data, offset)
                if target in choices:
                    if translated is None:
                        translated = bytearray(data)
                    pack_into("<I", translated, offset, choices[target])
        return data if translated is None else bytes(translated)

    def event(self, record):
        operation, address, width, value = record
        if isinstance(value, bytes):
            value = self.expected(address, value)
        elif width == 4:
            choices = self.fields.get(physical(address))
            if choices:
                value = choices.get(value, value)
        return operation, address, width, value


class OrderedCore(Core):
    """Leave holes in flat RAM so data accesses go through the I/O callback.

    Host reads and writes, including simulated ROM services, share the same
    bytes but do not represent individual processor instructions.
    """

    def __init__(self, windows):
        super().__init__()
        self.windows = []
        self.page_spans = None
        self.events = []
        self.reads = self.writes = self.transfers = 0
        cursor = 0
        for start, length in sorted(windows):
            end = start + length
            if not cursor <= start < end <= RAM_SIZE or (start | end) & 3:
                raise ValueError(f"Invalid ordered RAM window {start:#x}+{length:#x}")
            self.map_flat(cursor, start)
            self.windows.append((start, end, bytearray(length)))
            cursor = end
        self.map_flat(cursor, RAM_SIZE)

    def map_flat(self, start, end):
        if start < end:
            self.map(start, end - start)
            self.alias(ALIAS + start, start)

    def watch_pages(self, start, size, spans):
        """Translate this virtual window through the model's live MMU table."""
        self.page_start, self.page_end = start, start + size
        self.page_spans = spans

    def access(self, addr, width, write, value):
        for start, end, data in self.windows:
            if addr >= end or addr + width <= start:
                continue
            if addr < start or addr + width > end:
                raise AssertionError(f"Access crosses ordered RAM boundary at {addr:#x}")
            offset = addr - start
            if write:
                value &= (1 << (width * 8)) - 1
                data[offset:offset + width] = value.to_bytes(width, "little")
            else:
                value = int.from_bytes(data[offset:offset + width], "little")
            self.events.append(("write" if write else "read", addr, width, value))
            return value
        return None

    def page_access(self, address, width, write, value):
        # The I/O callback sees a virtual address both for an observed page
        # and for a load or store spanning two pages. The unobserved part of
        # a split access must still reach its usual flat physical RAM.
        result = shift = 0
        for base, size in self.page_spans(address, width):
            part = (value >> shift) & ((1 << (8 * size)) - 1) if write else None
            word = self.access(base, size, write, part)
            if write:
                if word is None:
                    super().poke(base, part.to_bytes(size, "little"))
            else:
                if word is None:
                    word = int.from_bytes(super().peek(base, size), "little")
                result |= word << shift
            shift += size * 8
        return result

    def set_mmio(self, callback):
        def observe(address, width, write, value):
            if self.page_spans and self.page_start <= address < self.page_end:
                return self.page_access(address, width, write, value)
            result = self.access(physical(address), width, write, value)
            if result is None:
                return callback(address, width, write, value)
            return result

        super().set_mmio(observe)

    def parts(self, address, size):
        """A host transfer can span any number of flat and observed regions."""
        limit = address + size
        for start, end, data in self.windows:
            if end <= address or start >= limit:
                continue
            if address < start:
                yield address, start - address, None
                address = start
            length = min(end, limit) - address
            yield address, length, memoryview(data)[address - start:address - start + length]
            address += length
        if address < limit:
            yield address, limit - address, None

    def poke(self, address, data):
        address = physical(address)
        data = bytes(data)
        for base, size, view in self.parts(address, len(data)):
            block = data[base - address:base - address + size]
            if view is None:
                super().poke(base, block)
            else:
                view[:] = block

    def peek(self, address, size):
        out = bytearray()
        for base, length, view in self.parts(physical(address), size):
            out.extend(super().peek(base, length) if view is None else view)
        return bytes(out)

    def transfer(self, operation, address, data):
        """Record the observed part of a ROM buffer, not the ROM bus cycles."""
        if self.page_spans and self.page_start <= address < self.page_end:
            spans = self.page_spans(address, len(data))
        else:
            spans = ((physical(address), len(data)),)
        cursor = 0
        for addr, size in spans:
            for base, length, view in self.parts(addr, size):
                if view is not None:
                    offset = cursor + base - addr
                    self.events.append((operation, base, length, data[offset:offset + length]))
            cursor += size

    def take(self):
        events, self.events = self.events, []
        reads = sum(event[0] == "read" for event in events)
        writes = sum(event[0] == "write" for event in events)
        self.reads += reads
        self.writes += writes
        self.transfers += len(events) - reads - writes
        return events

    def check(self, other, name, pointers=None):
        records = self.take()
        if pointers and pointers.fields:
            records = map(pointers.event, records)
        for index, (expected, actual) in enumerate(zip_longest(records, other.take())):
            if expected != actual:
                label = f"{name} RAM access {index}"
                if (expected and actual and expected[:3] == actual[:3] and
                        isinstance(expected[3], bytes)):
                    pairs = zip(expected[3], actual[3], strict=True)
                    for address, (left, right) in enumerate(pairs, expected[1]):
                        if left != right:
                            raise AssertionError(f"{label} {expected[0]} at {address:#x}")
                raise AssertionError(f"{label}: {describe(expected)} != {describe(actual)}")


def describe(event):
    if event and isinstance(event[3], bytes):
        return f"{event[0]} at {event[1]:#x} ({event[2]} bytes)"
    return str(event)
