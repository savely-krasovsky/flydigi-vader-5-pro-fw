"""BR23 CRC port and service boundaries for configuration record tests."""

from binascii import crc_hqx

from addresses import at
from kernel import seed_scheduler
from memory import Stacks

CRC = 0x1E3500
CRC_LOCK = at("crc_lock")
ADDRESS = at("boot_info", "address")
BUFFER = 0x1D000


class Storage(Stacks):
    def __init__(self, *, seed=True, **kwargs):
        super().__init__(**kwargs)
        self.regs.update({CRC: 0, CRC + 4: 0})
        if not self.split_startup:
            return
        if seed:
            seed_scheduler(self)
        self.call(self.symbols["os_mutex_create"], CRC_LOCK)

    def mmio(self, address, width, write, value):
        if write and address == CRC:
            self.regs[CRC + 4] = crc_hqx(bytes([value]), self.regs[CRC + 4])
        return super().mmio(address, width, write, value)


class Routing(Storage):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.response = 0
        self.hook("syscfg_btif_init", self.observe("address", "start"))
        self.hook("btif_area_read", self.observe("address", "read"))
        self.hook("btif_area_write", self.observe("address", "write"))
        for action in ("start", "read", "write"):
            self.hook("vm_" + action, self.observe("vm", action))
        self.hook("syscfg_file_init", self.observe("config", "start"))
        self.hook("syscfg_bin_read", self.observe("config", "read"))

    def script_accept(self, name, responses):
        replies = iter(responses)

        def accept(key, *_):
            result = next(replies)
            self.events.append((name, "accept", key, result))
            return result

        symbols = {"address": "btif_eara_check_id", "vm": "vm_accept",
                   "config": "syscfg_bin_check_id"}
        self.hook(symbols[name], accept)

    def observe(self, name, action):
        def record(key, data, size, _):
            args = () if action == "start" else (key, data, size)
            self.events.append((name, action, *args))
            return self.response & 0xFFFFFFFF
        return record
