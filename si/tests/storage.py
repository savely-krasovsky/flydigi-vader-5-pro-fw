"""BR23 CRC port and service boundaries for configuration record tests."""

from binascii import crc_hqx

from kernel import seed_scheduler
from memory import Stacks

CRC = 0x1E3500
CRC_LOCK = 0x6D3C
ADDRESS = 0x69E0
BUFFER = 0x1D000


class Storage(Stacks):
    def __init__(self, *, seed=True, **kwargs):
        super().__init__(**kwargs)
        self.regs.update({CRC: 0, CRC + 4: 0})
        if not self.split_startup:
            return
        if seed:
            seed_scheduler(self)
        self.call(self.symbols.get("mutex_create", 0x21C2), CRC_LOCK)

    def mmio(self, address, width, write, value):
        if write and address == CRC:
            self.regs[CRC + 4] = crc_hqx(bytes([value]), self.regs[CRC + 4])
        return super().mmio(address, width, write, value)


class Routing(Storage):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.response = 0
        for name, start, read, write in (("address", 0x1E29C86, 0x1E29D2C, 0x1E29D7C),
                                         ("vm", 0x1E0D322, 0x1E0D5C4, 0x1E0D8EA),
                                         ("config", 0x1E29E6E, 0x1E2A066, None)):
            self.hook(self.symbols.get(name + "_start", start), self.observe(name, "start"))
            self.hook(self.symbols.get(name + "_read", read), self.observe(name, "read"))
            if write:
                self.hook(self.symbols.get(name + "_write", write), self.observe(name, "write"))

    def script_accept(self, name, responses):
        entries = {"address": 0x1E29D14, "vm": 0x1E0D574, "config": 0x1E29F34}
        replies = iter(responses)

        def accept(key, *_):
            result = next(replies)
            self.events.append((name, "accept", key, result))
            return result

        self.hook(self.symbols.get(name + "_accept", entries[name]), accept)

    def observe(self, name, action):
        def record(key, data, size, _):
            args = () if action == "start" else (key, data, size)
            self.events.append((name, action, *args))
            return self.response & 0xFFFFFFFF
        return record
