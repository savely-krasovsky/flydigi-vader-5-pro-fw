"""Check the flash device API and every low-level request it issues."""

from diff_storage import StoragePair, WINDOWS
from nor import BASE, LIMIT, GEOMETRY, MAPPED, PARTITION, STATE, Nor
from storage import BUFFER


def compare(elf, app):
    pair = StoragePair(elf, app, (*WINDOWS, *GEOMETRY, (BUFFER, 1024), (MAPPED, 2048)), Nor)
    for machine in pair.both:
        machine.write(BUFFER, "7I", 1, PARTITION, 0, 0x4000, BASE, MAPPED, LIMIT)
    pair.call("flash_control", 0x1E0CE2C, 0x40045601, BUFFER, result=True)
    for command in (0x40045602, 0, 99, 100, 100, 101, 102, 103, 104, 202, 203, 205):
        pair.call("flash_control", 0x1E0CE2C, command, BUFFER, result=True)
    for density in (14, 16, 17, 19, 24):
        for machine in pair.both:
            machine.jedec = 0xC84000 | density
            machine.write(STATE, "3I", 0, 0, 0)
        for command in (103, 103, 100):
            pair.call("flash_control", 0x1E0CE2C, command, BUFFER, result=True)
    for machine in pair.both:
        machine.write(STATE + 4, "I", LIMIT)
        machine.store(BUFFER, bytes(range(256))*4)
        machine.erase_status = 9
    for command in (200, 201, 204):
        pair.call("flash_control", 0x1E0CE2C, command, BASE + 5, result=True)
    for offset in (0, BASE - 1, BASE, BASE + 1, LIMIT - 1):
        pair.call("flash_address", 0x862, offset, result=True)
        pair.call("flash_offset", 0x9A0, MAPPED + offset - BASE, result=True)
    for length in (0, 1, 2, 4, 255, 256, 257, 600):
        for offset in (BASE, BASE+1, BASE+254, BASE+255, LIMIT-1):
            pair.call("flash_write_at", 0x1E0CFDA, BUFFER, length, offset, result=True)
            pair.call("flash_write", 0x1E0D04C, BUFFER, offset, length, result=True)
        for offset in (BASE, BASE + 254, 0x200):
            if length or offset >= BASE:
                pair.call("flash_read_at", 0x1E0CF74, BUFFER, length, offset,
                          result=True, budget=50000)
                pair.call("flash_read", 0x1E0CFCC, BUFFER, offset, length,
                          result=True, budget=50000)
    return pair.results()
