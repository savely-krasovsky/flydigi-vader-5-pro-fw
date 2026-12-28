"""Mount a synthetic SDFILE image and issue operations through the real VFS."""

from binascii import crc_hqx
from struct import pack

from diff_storage import StoragePair, WINDOWS
from files import entry
from machine import require
from storage import BUFFER, Storage
from vfs import MOUNTS, bind_mounts

IMAGE = 0x6E00
MAPPED, PHYSICAL = 0x1FC0000, 0xC0000
RESOURCES = MAPPED+0x4000
BTIF, CONFIG = MAPPED+0x1000, MAPPED+0x2000
ROOT, TYPE, MODE, PATH = 0x18000, 0x18010, 0x18020, 0x18040
INFO = PATH+80


def header(name, offset, size, flags=0, last=False, *, alignment=0):
    fields = pack("<HIIBBH16s", 0, offset, size, flags, alignment, last, name)
    return pack("<H", crc_hqx(fields, 0))+fields


class FilePort(Storage):
    def __init__(self, **options):
        super().__init__(**options)
        self.start_stacks()
        self.cpu.map(MAPPED, 0x8000, writable=False)
        self.store(MAPPED, b"\xff"*0x8000)
        self.write(IMAGE, "4I", PHYSICAL, MAPPED, MAPPED, RESOURCES)
        self.store(ROOT, b"mnt/sdfile\0")
        self.store(TYPE, b"sdfile\0")
        self.store(MODE, b"r\0")
        self.store(MAPPED, header(b"root", 0, 0x4000, 3))
        self.store(MAPPED+32, header(b"BTIF", 0x1000, 4096))
        self.store(MAPPED+64, header(b"cfg_tool.bin", PHYSICAL+0x2000, 256, 16, True))
        self.store(RESOURCES, header(b"icons", 0, 96, 3))
        self.store(RESOURCES+32, header(b"one.bmp", 64, 8, 0, True))
        self.store(RESOURCES+64, b"abcdefgh01234567")
        self.store(RESOURCES+96, header(b"hello", 0, 40, 0, True)+b"greeting")
        self.hook(self.symbols.get("flash_write_at", 0x1E0CFDA), self.program)
        self.short = False

    def program(self, source, length, offset, *_):
        self.events.append((offset, length))
        require(PHYSICAL <= offset and offset+length <= PHYSICAL+0x8000, "Flash range")
        count = length-1 if self.short and length else length
        self.store(MAPPED+offset-PHYSICAL, self.load(source, count))
        return count


def setup(elf, app):
    pair = StoragePair(elf, app, (*WINDOWS, (MOUNTS, 8), (IMAGE, 24), (ROOT, 256),
                                  (BUFFER, 8192), (MAPPED, 0x8000), (0x4FB8, 12),
                                  (0x117A8, 8), (0x6E58, 24)), FilePort)
    mount = pair.call("file_mount", 0x1E2BB20, 0, ROOT, TYPE, 0, 0, result=True, budget=30000)
    require(mount and pair.factory.read(mount+156, "BB") == (1, 2), "Two volumes")
    require(bind_mounts(pair) == (mount,), "SDFILE mount")
    pair.windows += ((mount, 160),)
    return pair, mount


def open_file(pair, path):
    for cpu in pair.both:
        cpu.store(PATH, path+b"\0")
    return pair.call("file_open", 0x1E2B43A, PATH, MODE, result=True, budget=150000)


def close(pair, file):
    return pair.call("file_close", 0x1E2B54E, file, result=True, budget=30000)


def seek(pair, file, offset, origin=0):
    return pair.call("file_seek", 0x1E2B5E4, file, offset & 0xffffffff, origin, result=True)


def compare(elf, app):
    pair, mount = setup(elf, app)
    for cpu in pair.both:
        cpu.store(PATH, b"unknown\0")
    head = pair.factory.read(MOUNTS, "II")
    require(not pair.call("file_mount", 0x1E2BB20, 0, ROOT, PATH, 0, 0, result=True,
                          budget=30000), "Unregistered file system")
    require(pair.factory.read(MOUNTS, "II") == head, "Failed mount preserves the volume list")
    available = pair.factory.read(0x4FC0, "I")
    require(not pair.call("file_mount", 0x1E2BB20, PATH, ROOT, TYPE, 0, 0, result=True),
            "Unknown backing device")
    require(pair.factory.read(MOUNTS, "II") == head, "Missing device altered mount list")

    # SDFILE distinguishes a missing path pointer from a name that is
    # absent on disk. The descriptor must stay untouched.
    descriptor = (mount, mount + 12, mount + 24, 0)
    for cpu in pair.both:
        cpu.write(BUFFER, "4I", *descriptor)
    require(pair.call("sd_open", 0x1E2B8D2, BUFFER, 0, MODE, result=True) == (-254 & 0xffffffff),
            "Missing SDFILE path")
    require(pair.factory.read(BUFFER, "4I") == descriptor and
            pair.factory.read(0x4FC0, "I") == available, "Resources after failed open")

    for path in (b"missing", b"mnt/sdfile/bad/name", b"mnt/sdfile/app/last", b"mnt/sdfile/res/absent"):
        require(not open_file(pair, path), "No file")
    for path, start, size in ((b"app/btif", BTIF, 4096), (b"app/cfg_tool.bin", CONFIG, 256),
                              (b"res/icons/ONE.bmp", RESOURCES+64, 8), (b"res/hello", RESOURCES+128, 8)):
        file = open_file(pair, b"mnt/sdfile/"+path)
        require(file and pair.factory.read(mount+72, "I") == (2,), "Mount held")
        pair.call("file_attributes", 0x1E2B51A, file, INFO)
        require(pair.factory.read(INFO, "B3xII") == (0, size, start), "File attributes")
        require(pair.call("sd_length", 0x1E2BAA8, file, result=True) == size, "Length")
        pair.call("sd_get_name", 0x1E2BAC4, file, INFO+32, 32, result=True)
        require(seek(pair, file, 3, 2) == 0, "End-relative seek")
        count = pair.call("file_read", 0x1E2B66C, file, BUFFER, 7, result=True)
        require(count == 3 and pair.factory.load(BUFFER, 7) == pair.factory.load(start+size-3, 7),
                "Copy before clipping the returned length")
        require(pair.call("sd_tell", 0x1E2BAB6, file, result=True) == size, "Read cursor")
        seek(pair, file, -2, 1)
        seek(pair, file, 777, 3)
        require(pair.call("sd_tell", 0x1E2BAB6, file, result=True) == size-2, "Relative cursor")
        require(close(pair, file) == 0 and pair.factory.read(mount+72, "I") == (1,), "Close")

    # Normal mounts start zeroed. A prefilled descriptor exposes the
    # exact part of the 16-byte volume label that SDFILE owns.
    for cpu in pair.both:
        cpu.store(BUFFER, b"?"*160)
    require(pair.call("sd_mount", 0x1E2B6A8, BUFFER, 0, result=True) == 0, "Mount volumes")
    for cpu in pair.both:
        res, app_base = cpu.read(BUFFER+24, "II")
        require(app_base == MAPPED and cpu.load(BUFFER+41, 16) == b"app\0"+b"?"*12,
                "Application volume label")
        require(res and cpu.read(res+4, "I") == (RESOURCES,) and
                cpu.load(res+17, 16) == b"res"+bytes(13), "Zeroed resource volume")
    return pair.results()


def compare_names(elf, app):
    pair, _ = setup(elf, app)
    for path in (b"", b"/", b"//", b"app/cfg", b"/aBc/", b"x"*15, b"x"*16, b"/"+b"x"*40+b"/z"):
        for cpu in pair.both:
            cpu.store(PATH, path+b"\0")
            cpu.store(BUFFER, b"?"*17)
        pair.call("sd_path_component", 0x1E2B70C, PATH, BUFFER, result=True)
    for name in (b"", b"config.bin", b"a", b"1234567890123456", b"TeSt.aBc"):
        for pattern in (b"CONFIG.BIN", b"c?nf?g.BiN", b"a*", b"?*", b"*.abc", b"test.*", name.lower()):
            for cpu in pair.both:
                cpu.write(BUFFER, "16s16s", name, pattern)
            pair.call("sd_name_compare", 0x1E2B75C, BUFFER, BUFFER+16, result=True)
    for cpu in pair.both:
        cpu.store(MAPPED+32, b"\0\0")
        cpu.store(RESOURCES, b"\0\0")
    file = open_file(pair, b"mnt/sdfile/app/cfg_tool.bin")
    require(file and not close(pair, file), "Skip damaged entry before a valid file")
    require(not open_file(pair, b"mnt/sdfile/app/btif"), "Invalid application entry")
    require(not open_file(pair, b"mnt/sdfile/res/icons"), "Invalid resource entry")

    # Valid non-matches do not exhaust the bad-record budget.
    target = header(b"BTIF", 0x1000, 4096, last=True)
    bad = b"\xff"*32
    for entries, found in ((bad*31, True), (bad*32, False), (header(b"other", 0, 0)*35, True)):
        for cpu in pair.both:
            cpu.store(MAPPED+32, entries+target)
        file = open_file(pair, b"mnt/sdfile/app/btif")
        require(bool(file) == found, "SDFILE directory retry limit")
        if file:
            close(pair, file)
    return pair.results()


def compare_write(elf, app):
    pair, _ = setup(elf, app)
    file = open_file(pair, b"mnt/sdfile/app/btif")

    def write(length):
        return pair.call("file_write", 0x1E2B630, file, BUFFER, length, result=True, budget=200000)

    for alignment in (0, 1):
        for cpu in pair.both:
            cpu.write(0x69C0, "B", alignment)
            cpu.store(BTIF, b"\xff"*4096)
            cpu.store(BUFFER, bytes(range(256))*17)
        seek(pair, file, 0)
        require(write(0) == 0 and pair.factory.events == [(PHYSICAL+4096, 0)],
                "Zero-length programming reaches the flash port")
        require(write(513) == 513 and pair.factory.events == [(PHYSICAL+4096, 513)], "Program")
        seek(pair, file, 0)
        for cpu in pair.both:
            cpu.store(BUFFER+512, b"\x01")
        require(write(513) == (-250 & 0xffffffff) and not pair.factory.events, "Erase required")
        for cpu in pair.both:
            cpu.short = True
        seek(pair, file, 520)
        require(write(4) == 3 and pair.factory.read(BTIF+520, "4B") == (0, 1, 2, 255), "Short write")
        require(pair.call("sd_tell", 0x1E2BAB6, file, result=True) == 520, "Retain position")
        for cpu in pair.both:
            cpu.short = False
        seek(pair, file, 35, 2)
        require(write(300) == 35, "Clip write at file boundary")
    close(pair, file)
    return pair.results()


def compare_records(elf, app):
    pair, mount = setup(elf, app)
    pair.windows += ((0x6D98, 84),)
    for cpu in pair.both:
        cpu.store(CONFIG+4, entry(121, b"default"))
        override = entry(121, b"preferred")
        cpu.write(BTIF+512, "I", len(override))
        cpu.store(BTIF+516, override)
        cpu.store(BUFFER, b"123456")
    require(pair.call("address_start", 0x1E29C86, result=True, budget=50000) == 0, "Address partition")
    pair.call("address_write", 0x1E29D7C, 102, BUFFER, 6, result=True, budget=50000)
    require(pair.factory.load(BTIF, 10) == entry(102, b"123456"), "Address record")
    for expected in (b"preferred", b"default"):
        pair.call("config_start", 0x1E29E6E, result=True, budget=50000)
        pair.call("config_read", 0x1E2A066, 121, BUFFER, 32, result=True)
        require(pair.factory.load(BUFFER, len(expected)) == expected, "Override and defaults")
        for cpu in pair.both:
            cpu.write(BTIF+512, "I", 0)
    require(pair.factory.read(mount+72, "I") == (1,), "All handles released")
    return pair.results()


def compare_release(elf, app):
    pair, mount = setup(elf, app)
    first = open_file(pair, b"mnt/sdfile/app/btif")
    second = open_file(pair, b"mnt/sdfile/res/hello")
    require(pair.factory.read(mount+72, "I") == (3,), "Two open files")
    # Model a filesystem without a seek method. Keep sd_close for the
    # live handles, and observe whether unmount runs after unlinking.
    ops, unmount = INFO, 0x1DF0420
    pair.bind_pointer(ops+60, 0x1E2BAE8, "sd_close")
    for cpu in pair.both:
        cpu.store(ops, bytes(100))
        table, = cpu.read(mount+8, "I")
        cpu.write(ops+8, "I", unmount)
        cpu.write(ops+60, "I", cpu.read(table+60, "I")[0])
        cpu.write(mount+8, "I", ops)
        cpu.hook(unmount, lambda owner, *_, m=cpu:
                 m.events.append((owner, m.read(MOUNTS, "II"))) or 0)
    before = pair.factory.load(first, 16)
    require(seek(pair, first, 3) == 0 and pair.factory.load(first, 16) == before,
            "Missing seek is a no-op")
    for cpu in pair.both:
        cpu.write(mount+156, "B", 0)
        cpu.write(mount+72, "I", 2)
    require(not open_file(pair, b"mnt/sdfile/app/btif"), "Ignore inactive mount")
    require(seek(pair, first, 0) == (-19 & 0xffffffff), "Media absent")
    require(not pair.call("file_read", 0x1E2B66C, second, BUFFER, 1, result=True), "No read")
    require(not pair.call("file_write", 0x1E2B630, first, BUFFER, 1, result=True), "No write")
    pair.windows = tuple(window for window in pair.windows if window != (mount, 160))
    for file in (second, first):
        require(close(pair, file) == (-22 & 0xffffffff), "Close after removal")
        expected = [(mount, (MOUNTS, MOUNTS))] if file == first else []
        require(pair.factory.events == expected, "Unmount only after unlinking the last handle")
    require(pair.factory.read(MOUNTS, "II") == (MOUNTS, MOUNTS), "Last close unlinks the mount")
    return pair.results()
