"""Synthetic VM partitions with power loss at different bank transitions."""

from board import CONTROLLER
from nor import STATE, VM_DATA, Nor

VM = CONTROLLER + 5000
BUSY = CONTROLLER + 80
EMPTY = 0xFFFFFFFF
CURRENT = 0x55AAAA55
COPYING = 0xDDEEBB77
COPIED = 0xDDEEAA55


class Vm(Nor):
    def prepare(self, first=EMPTY, second=EMPTY, body=b"", other=b"", size=8192, alignment=0):
        self.store(VM_DATA, b"\xff"*0x5000)
        self.store(VM, bytes(368))
        self.write(STATE + 12, "B", alignment)
        self.write(STATE + 24, "I", size)
        spare = VM_DATA + min(size, 16384)//2
        self.write(VM_DATA, "I", first)
        self.write(spare, "I", second)
        self.store(VM_DATA + 4, body)
        self.store(spare + 4, other)
