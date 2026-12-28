"""Provide typed record bodies at the SI nonvolatile storage boundary."""

from board import controller
from machine import require
from memory import Stacks

COLORS = controller("colors")
USER = controller("switch_user")
FACTORY = controller("switch_factory")


class Records(Stacks):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.records = {}
        self.hook("records_read", self.read_record)
        self.hook("records_write", self.write_record)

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
