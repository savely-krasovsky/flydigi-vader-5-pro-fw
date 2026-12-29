"""Mapped record files and simulated I/O below the storage backends."""

from binascii import crc_hqx
from struct import pack

from machine import require
from storage import Storage

MAPPING = 0x1E00000
BTIF = 0x1FC0000
CONFIG = 0x1FC2000
FILES = {b"mnt/sdfile/app/btif": BTIF, b"mnt/sdfile/app/cfg_tool.bin": CONFIG}
HANDLE = 0x1D100
ERASED = bytes([255]) * 4096


def header(name, offset, length, flags=0, last=False, *, alignment=0):
    fields = pack("<HIIBBH16s", 0, offset, length, flags, alignment, last, name)
    return pack("<H", crc_hqx(fields, 0))+fields


def entry(key, body):
    return pack("<I", (len(body) << 20) | (key << 8) | (crc_hqx(body, 0) & 255)) + body


class Files(Storage):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.start_stacks()
        self.cpu.map(BTIF, 0x4000, writable=False)
        self.store(BTIF, ERASED)
        self.store(CONFIG, ERASED)
        self.missing = set()
        self.short = False
        self.opened = None
        self.size = {BTIF: len(ERASED), CONFIG: len(ERASED)}
        for name in ("file_open", "file_attributes", "file_close", "file_flash_offset",
                     "file_seek", "file_write", "flash_control"):
            self.hook(name, getattr(self, name))

    def file_open(self, path, mode, *_):
        require(self.opened is None and self.load(mode, 2) == b"r\0", "Record file open")
        name = bytearray()
        while len(name) < 80:
            byte = self.load(path + len(name), 1)[0]
            if not byte:
                break
            name.append(byte)
        base = FILES[bytes(name)]
        self.events.append(("open", base))
        if base in self.missing:
            return 0
        self.opened = base
        self.position = 0
        return HANDLE

    def file_attributes(self, handle, info, *_):
        require(handle == HANDLE and self.opened, "File attributes")
        self.events.append(("attributes", self.opened))
        self.write(info, "III", 0, self.size[self.opened], self.opened)
        return 0

    def file_close(self, handle, *_):
        require(handle == HANDLE and self.opened, "File close")
        self.events.append(("close", self.opened))
        self.opened = None
        return 0

    def file_flash_offset(self, address, *_):
        require(address == BTIF, "Address partition")
        return address - MAPPING

    def file_seek(self, handle, offset, origin, _):
        require(handle == HANDLE and self.opened and origin == 0, "File seek")
        self.position = offset
        self.events.append(("seek", offset))
        return 0

    def file_write(self, handle, data, size, _):
        require(handle == HANDLE and self.opened == BTIF, "Address file write")
        payload = self.load(data, size)
        self.events.append(("write", payload))
        if self.short:
            return size - 1
        self.store(self.opened + self.position, payload)
        return size

    def flash_control(self, command, offset, *_):
        require(command in (200, 204), "Unexpected erase command")
        self.events.append(("erase", command, offset))
        self.store(offset + MAPPING, ERASED[:256 if command == 204 else 4096])
        return 0
