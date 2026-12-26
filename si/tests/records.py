"""Provide typed record bodies at the SI nonvolatile storage boundary."""

from board import CONTROLLER
from memory import Stacks
from machine import require

COLORS = CONTROLLER + 695
USER = CONTROLLER + 1756
FACTORY = CONTROLLER + 3444


class Records(Stacks):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.records = {}
        self.hook(self.symbols.get("records_read", 0x1E29A7E), self.read_record)
        self.hook(self.symbols.get("records_write", 0x1E29B48), self.write_record)

    def read_record(self, key, dst, size, _):
        self.events.append(("read", key, size))
        data = self.records[key]
        require(len(data) == size, f"Unexpected size for record {key}")
        self.store(dst, data)
        return size

    def write_record(self, key, src, size, _):
        data = self.load(src, size)
        self.events.append(("write", key, data))
        self.records[key] = data
        return size


class PartialRecords(Records):
    def read_record(self, key, dst, size, _):
        data = self.records[key]
        require(len(data) <= size, "Oversized record fixture")
        self.events.append((key, dst, size))
        if data:
            self.store(dst, data)
        return len(data)
