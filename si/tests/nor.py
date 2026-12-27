"""Page-level NOR model for the flash and virtual memory record drivers."""

from board import CONTROLLER
from machine import require
from storage import Storage

STATE = CONTROLLER + 1288
LOCK = CONTROLLER + 2204
BASE = 0x20000
MAPPED = 0x1F80000
LIMIT = 0x80000
PARTITION = BASE + 0x4000
VM_DATA = MAPPED + PARTITION - BASE
WINDOW = 0x1F0300
GEOMETRY = ((STATE, 36), (LOCK, 80))


class Nor(Storage):
    physical_base = BASE
    mapped_base = MAPPED

    def mapped_address(self, offset):
        return self.mapped_base + offset - self.physical_base

    def map_nor(self):
        self.cpu.map(self.mapped_base, LIMIT - self.physical_base, writable=False)
        self.store(self.mapped_base, b"\xff" * (LIMIT - self.physical_base))

    def __init__(self, *, mock_port=True, **kwargs):
        super().__init__(**kwargs)
        self.map_nor()
        self.regs.update(dict.fromkeys((WINDOW, WINDOW + 8, WINDOW + 12), 0))
        if self.split_startup:
            self.call(self.symbols.get("mutex_create", 0x21C2), LOCK)
        self.write(STATE, "9I", LIMIT, LIMIT, 0, 0, PARTITION, 0, 0x2000,
                   self.physical_base, self.mapped_base)
        self.jedec = 0xC84013
        self.erase_status = 0
        if not mock_port:
            return
        for name, address in (("nor_read", 0x7E6), ("nor_program", 0x938),
                              ("nor_invalidate", 0x9BC), ("nor_erase", 0xA06),
                              ("nor_read_id", 0xB04)):
            self.hook(self.symbols.get(name, address), getattr(self, name))

    def nor_read(self, output, address, size, _):
        require(address < self.physical_base, "Unexpected direct port")
        self.events.append(("read", address, size))
        self.store(output, bytes((address + i) & 255 for i in range(size)))
        return size

    def nor_program(self, data, address, size, dma):
        require(dma in (0, 1) and self.physical_base <= address and address + size <= LIMIT,
                "Programming range")
        require((address & 255) + size <= 256, "Page boundary crossed")
        body = self.load(data, size)
        self.events.append(("program DMA" if dma else "program", address, body))
        mapped = self.mapped_address(address)
        old = self.load(mapped, size)
        self.store(mapped, bytes(a & b for a, b in zip(body, old)))
        return 0

    def nor_invalidate(self, address, length, *_):
        self.events.append(("invalidate", address, length))
        return 0

    def nor_erase(self, command, address, *_):
        self.events.append(("erase", command, address))
        size = {200: 4096, 201: 65536, 204: 256}[command]
        base = address & -size
        require(self.physical_base <= base and base + size <= LIMIT, "Erasure range")
        self.store(self.mapped_address(base), b"\xff" * size)
        return self.erase_status

    def nor_read_id(self, *_):
        self.events.append(("read ID",))
        self.write(STATE + 8, "I", self.jedec)
        return 0
