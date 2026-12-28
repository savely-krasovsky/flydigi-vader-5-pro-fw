"""Synthetic VM partitions with power loss at different bank transitions."""

from addresses import size
from board import controller
from nor import VM_DATA, Nor

VM = controller("vm")
BUSY = controller("vm_busy")
EMPTY = 0xFFFFFFFF
CURRENT = 0x55AAAA55
COPYING = 0xDDEEBB77
COPIED = 0xDDEEAA55


class Vm(Nor):
    def prepare(self, first=EMPTY, second=EMPTY, body=b"", other=b"", capacity=8192, alignment=0):
        self.store(VM_DATA, b"\xff"*0x5000)
        self.store(VM, bytes(size("VmState")))
        self.write(controller("flash.partition"), "B", alignment)
        self.write(controller("flash.partition.size"), "I", capacity)
        spare = VM_DATA + min(capacity, 16384)//2
        self.write(VM_DATA, "I", first)
        self.write(spare, "I", second)
        self.store(VM_DATA + 4, body)
        self.store(spare + 4, other)
