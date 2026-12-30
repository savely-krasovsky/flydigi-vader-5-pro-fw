"""Mount a synthetic SDFILE image and issue operations through the real VFS."""

from addresses import at, field, size
from files import entry, header
from machine import require
from storage import BUFFER, Storage
from test_diff_storage import StoragePair, WINDOWS
from vfs import IMAGE, MOUNTS, bind_mounts

MAPPED, PHYSICAL = 0x1FC0000, 0xC0000
RESOURCES = MAPPED+0x4000
BTIF, CONFIG = MAPPED+0x1000, MAPPED+0x2000
ROOT, TYPE, MODE, PATH = 0x18000, 0x18010, 0x18020, 0x18040
INFO = PATH+80
REFERENCES, LABEL = field("Mount.references"), field("Volume.name")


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
        self.hook("flash_write_at", self.program)
        self.short = False

    def unmount(self, owner, *_):
        links = tuple(self.origin(link) for link in self.read(MOUNTS, "II"))
        self.events.append((owner, links))
        return 0

    def program(self, source, length, offset, *_):
        self.events.append((offset, length))
        require(PHYSICAL <= offset and offset+length <= PHYSICAL+0x8000, "Flash range")
        count = length-1 if self.short and length else length
        self.store(MAPPED+offset-PHYSICAL, self.load(source, count))
        return count


def setup(elf, app):
    pair = StoragePair(elf, app, (*WINDOWS, (MOUNTS, size("ListHead")), (IMAGE, size("SdImage")),
                                  (ROOT, 256), (BUFFER, 8192), (MAPPED, 0x8000),
                                  (at("heap_end"), 12), (at("free_list"), 8),
                                  (at("bin_cfg"), size("bin_cfg"))), FilePort)
    mount = pair.call("mount", 0, ROOT, TYPE, 0, 0, result=True, budget=30000)
    require(mount and pair.factory.read(mount + field("Mount.active"), "BB") == (1, 2),
            "Two volumes")
    require(bind_mounts(pair) == (mount,), "SDFILE mount")
    pair.windows += ((mount, size("Mount")),)
    return pair, mount


def open_file(pair, path):
    for cpu in pair.both:
        cpu.store(PATH, path+b"\0")
    return pair.call("fopen", PATH, MODE, result=True, budget=150000)


def close(pair, file):
    return pair.call("fclose", file, result=True, budget=30000)


def seek(pair, file, offset, origin=0):
    return pair.call("fseek", file, offset & 0xffffffff, origin, result=True)


def test_first_file_allocation_failure(elf, app):
    # Soundbox has a static FILE slot. SI uses the heap even for the first handle.
    pair, mount = setup(elf, app)
    available = pair.factory.read(at("heap_available"), "I")
    for cpu in pair.both:
        cpu.hook("malloc", lambda length, *_, m=cpu: m.events.append(length) or 0)
    require(not open_file(pair, b"mnt/sdfile/app/btif"), "No handle without memory")
    require(pair.factory.events == [16], "Allocate one FILE before opening the entry")
    require(pair.factory.read(mount + REFERENCES, "I") == (1,) and
            pair.factory.read(at("heap_available"), "I") == available,
            "Failed open preserves the mount reference and free heap")
    return pair.results()


def test_vfs(elf, app):
    pair, mount = setup(elf, app)
    for cpu in pair.both:
        cpu.store(PATH, b"unknown\0")
    head = pair.factory.read(MOUNTS, "II")
    require(not pair.call("mount", 0, ROOT, PATH, 0, 0, result=True,
                          budget=30000), "Unregistered file system")
    require(pair.factory.read(MOUNTS, "II") == head, "Failed mount preserves the volume list")
    available = pair.factory.read(at("heap_available"), "I")
    require(not pair.call("mount", PATH, ROOT, TYPE, 0, 0, result=True),
            "Unknown backing device")
    require(pair.factory.read(MOUNTS, "II") == head, "Missing device altered mount list")

    # SDFILE distinguishes a missing path pointer from a name that is
    # absent on disk. The descriptor must stay untouched.
    descriptor = (mount, mount + field("Mount.device"), mount + field("Mount.first"), 0)
    for cpu in pair.both:
        cpu.write(BUFFER, "4I", *descriptor)
    require(pair.call("sd_open", BUFFER, 0, MODE, result=True) == (-254 & 0xffffffff),
            "Missing SDFILE path")
    require(pair.factory.read(BUFFER, "4I") == descriptor and
            pair.factory.read(at("heap_available"), "I") == available,
            "Resources after failed open")

    for path in (b"missing", b"mnt/sdfile/bad/name", b"mnt/sdfile/app/last",
                 b"mnt/sdfile/res/absent"):
        require(not open_file(pair, path), "No file")
    for path, start, length in ((b"app/btif", BTIF, 4096), (b"app/cfg_tool.bin", CONFIG, 256),
                                (b"res/icons/ONE.bmp", RESOURCES+64, 8),
                                (b"res/hello", RESOURCES+128, 8)):
        file = open_file(pair, b"mnt/sdfile/"+path)
        require(file and pair.factory.read(mount + REFERENCES, "I") == (2,), "Mount held")
        pair.call("fget_attrs", file, INFO)
        require(pair.factory.read(INFO, "B3xII") == (0, length, start), "File attributes")
        require(pair.call("sd_length", file, result=True) == length, "Length")
        pair.call("sd_get_name", file, INFO+32, 32, result=True)
        require(seek(pair, file, 3, 2) == 0, "End-relative seek")
        count = pair.call("sd_read", file, BUFFER, 7, result=True)
        require(count == 3 and pair.factory.load(BUFFER, 7) == pair.factory.load(start+length-3, 7),
                "Copy before clipping the returned length")
        require(pair.call("sd_tell", file, result=True) == length, "Read cursor")
        seek(pair, file, -2, 1)
        seek(pair, file, 777, 3)
        require(pair.call("sd_tell", file, result=True) == length-2, "Relative cursor")
        require(close(pair, file) == 0 and pair.factory.read(mount + REFERENCES, "I") == (1,),
                "Close")

    # Normal mounts start zeroed. A prefilled descriptor exposes the
    # exact part of the 16-byte volume label that SDFILE owns.
    for cpu in pair.both:
        cpu.store(BUFFER, b"?"*size("Mount"))
    require(pair.call("sd_mount", BUFFER, 0, result=True) == 0, "Mount volumes")
    for cpu in pair.both:
        volume = BUFFER + field("Mount.first")
        res, app_base = cpu.read(volume, "II")
        require(app_base == MAPPED and cpu.load(volume + LABEL, 16) == b"app\0"+b"?"*12,
                "Application volume label")
        require(res and cpu.read(res + field("Volume.offset"), "I") == (RESOURCES,) and
                cpu.load(res + LABEL, 16) == b"res"+bytes(13), "Zeroed resource volume")
    return pair.results()


def test_names(elf, app):
    pair, _ = setup(elf, app)
    for path in (b"", b"/", b"//", b"app/cfg", b"/aBc/", b"x"*15, b"x"*16, b"/"+b"x"*40+b"/z"):
        for cpu in pair.both:
            cpu.store(PATH, path+b"\0")
            cpu.store(BUFFER, b"?"*17)
        pair.call("sd_path_component", PATH, BUFFER, result=True)
    for name in (b"", b"config.bin", b"a", b"1234567890123456", b"TeSt.aBc"):
        for pattern in (b"CONFIG.BIN", b"c?nf?g.BiN", b"a*", b"?*", b"*.abc", b"test.*",
                        name.lower()):
            for cpu in pair.both:
                cpu.write(BUFFER, "16s16s", name, pattern)
            pair.call("sd_name_compare", BUFFER, BUFFER+16, result=True)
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


def test_write(elf, app):
    pair, _ = setup(elf, app)
    file = open_file(pair, b"mnt/sdfile/app/btif")

    def write(length):
        return pair.call("fwrite", file, BUFFER, length, result=True, budget=200000)

    for alignment in (0, 1):
        for cpu in pair.both:
            cpu.write(at("boot_info", "vm.alignment"), "B", alignment)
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
        require(write(4) == 3 and pair.factory.read(BTIF+520, "4B") == (0, 1, 2, 255),
                "Short write")
        require(pair.call("sd_tell", file, result=True) == 520, "Retain position")
        for cpu in pair.both:
            cpu.short = False
        seek(pair, file, 35, 2)
        require(write(300) == 35, "Clip write at file boundary")
    close(pair, file)
    return pair.results()


def test_records(elf, app):
    pair, mount = setup(elf, app)
    pair.windows += ((at("btif_cfg"), size("btif_cfg")),)
    for cpu in pair.both:
        cpu.store(CONFIG+4, entry(121, b"default"))
        override = entry(121, b"preferred")
        cpu.write(BTIF+512, "I", len(override))
        cpu.store(BTIF+516, override)
        cpu.store(BUFFER, b"123456")
    require(pair.call("syscfg_btif_init", result=True, budget=50000) == 0, "Address partition")
    pair.call("btif_area_write", 102, BUFFER, 6, result=True, budget=50000)
    require(pair.factory.load(BTIF, 10) == entry(102, b"123456"), "Address record")
    for expected in (b"preferred", b"default"):
        pair.call("syscfg_file_init", result=True, budget=50000)
        pair.call("syscfg_bin_read", 121, BUFFER, 32, result=True)
        require(pair.factory.load(BUFFER, len(expected)) == expected, "Override and defaults")
        for cpu in pair.both:
            cpu.write(BTIF+512, "I", 0)
    require(pair.factory.read(mount + REFERENCES, "I") == (1,), "All handles released")
    return pair.results()


def test_release(elf, app):
    pair, mount = setup(elf, app)
    first = open_file(pair, b"mnt/sdfile/app/btif")
    second = open_file(pair, b"mnt/sdfile/res/hello")
    require(pair.factory.read(mount + REFERENCES, "I") == (3,), "Two open files")
    # Model a filesystem without a seek method. Keep sd_close for the
    # live handles, and observe whether unmount runs after unlinking.
    ops, unmount = INFO, 0x1DF0420
    fs, close_file = mount + field("Mount.fs"), field("FileSystem.close")
    pair.bind_pointer(ops + close_file, "sd_close")
    for cpu in pair.both:
        cpu.store(ops, bytes(size("FileSystem")))
        table, = cpu.read(fs, "I")
        cpu.write(ops + field("FileSystem.unmount"), "I", unmount)
        cpu.write(ops + close_file, "I", cpu.read(table + close_file, "I")[0])
        cpu.write(fs, "I", ops)
        cpu.hook(unmount, cpu.unmount)
    before = pair.factory.load(first, 16)
    require(seek(pair, first, 3) == 0 and pair.factory.load(first, 16) == before,
            "Missing seek is a no-op")
    for cpu in pair.both:
        cpu.write(mount + field("Mount.active"), "B", 0)
        cpu.write(mount + REFERENCES, "I", 2)
    require(not open_file(pair, b"mnt/sdfile/app/btif"), "Ignore inactive mount")
    require(seek(pair, first, 0) == (-19 & 0xffffffff), "Media absent")
    require(not pair.call("fwrite", first, BUFFER, 1, result=True), "No write")
    pair.windows = tuple(window for window in pair.windows if window != (mount, size("Mount")))
    for file in (second, first):
        require(close(pair, file) == (-22 & 0xffffffff), "Close after removal")
        expected = [(mount, (MOUNTS, MOUNTS))] if file == first else []
        require(pair.factory.events == expected, "Unmount only after unlinking the last handle")
    require(pair.factory.read(MOUNTS, "II") == (MOUNTS, MOUNTS), "Last close unlinks the mount")
    return pair.results()
