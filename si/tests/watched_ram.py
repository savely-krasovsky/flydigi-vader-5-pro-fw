"""Record the data accesses to selected physical RAM windows."""

from pi32v2_emu import Core

from pointers import ALIAS, RAM_SIZE, physical


class WatchedCore(Core):
    """Leave holes in flat RAM so data accesses go through the I/O callback.

    Host reads and writes, including simulated ROM services, share the same
    bytes but do not represent individual processor instructions.
    """

    def __init__(self, windows):
        super().__init__()
        self.windows = []
        self.events = []
        cursor = 0
        for start, length in sorted(windows):
            end = start + length
            if not cursor <= start < end <= RAM_SIZE or (start | end) & 3:
                raise ValueError(f"Invalid watched RAM window {start:#x}+{length:#x}")
            self.map_flat(cursor, start)
            self.windows.append((start, end, bytearray(length)))
            cursor = end
        self.map_flat(cursor, RAM_SIZE)

    def map_flat(self, start, end):
        if start < end:
            self.map(start, end - start)
            self.alias(ALIAS + start, start)

    def access(self, addr, width, write, value):
        for start, end, data in self.windows:
            if addr >= end or addr + width <= start:
                continue
            if addr < start or addr + width > end:
                raise AssertionError(f"Access crosses a watched RAM boundary at {addr:#x}")
            offset = addr - start
            if write:
                value &= (1 << (width * 8)) - 1
                data[offset:offset + width] = value.to_bytes(width, "little")
            else:
                value = int.from_bytes(data[offset:offset + width], "little")
            self.events.append(("write" if write else "read", addr, width, value))
            return value
        return None

    def set_mmio(self, callback):
        def observe(address, width, write, value):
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
        address = physical(address)
        for base, length, view in self.parts(address, len(data)):
            if view is not None:
                offset = base - address
                self.events.append((operation, base, length, data[offset:offset + length]))

    def take(self):
        events, self.events = self.events, []
        return events
