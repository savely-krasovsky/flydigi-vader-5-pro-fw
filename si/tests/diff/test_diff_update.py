"""Exercise the SI dual-image storage path using synthetic NOR data."""

from binascii import crc_hqx
from itertools import product
from random import Random
from struct import pack, unpack_from

from addresses import at, field, size
from board import CONTROLLER, controller
from kernel import LOCK_DEPTH
from machine import RETURN, require
from nor import BASE, MAPPED, Nor
from storage import BUFFER
from test_diff_kernel import KernelPair


class UpdatePort(Nor):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.ack_after = 0
        self.hook("task_delay", self.delay)
        self.hook("watchdog_feed",
                  lambda *_: self.events.append(("feed",)))

    def delay(self, ticks, *_):
        self.events.append(("delay", ticks))
        if self.ack_after:
            self.ack_after -= 1
            if not self.ack_after:
                self.write(controller("update_ready"), "B", 1)


def test_update(elf, app):
    pair = KernelPair(elf, app, ((BUFFER, 1024), (CONTROLLER, size("Controller"))), UpdatePort)
    rng = Random(0x1E0F192)
    body = rng.randbytes(1024)
    for cpu in pair.both:
        cpu.store(BUFFER, body)
        cpu.write(at("boot_info", "map"), "I", BASE)
    require(pair.call("update_base", result=True) == BASE, "Running image base")
    for seed, length in product((0, 0x1234, 0xffff), (0, 1, 17, 32, 255, 512, 1024)):
        result = pair.call("update_crc", seed, BUFFER, length, result=True, budget=20000)
        require(result == crc_hqx(body[:length], seed), "Continued image CRC")
    for call in ("update_header_crc", "update_entry_crc"):
        require(pair.call(call, BUFFER+2, result=True) == crc_hqx(body[2:32], 0),
                "Directory entry check")
    for arg, result in ((0, -2), (BUFFER, -1), (BUFFER, 0)):
        if not result:
            for cpu in pair.both:
                cpu.write(arg, "H", crc_hqx(body[2:32], 0))
        require(pair.call("update_validate", arg, result=True) == result & 0xffffffff,
                "Entry validation")
    for offset in range(0, 512, 32):
        pair.call("update_transform", rng.randrange(65536), BUFFER+offset, offset)
    for offset in (1, 3, 4, 31, 33, 0xffff, 0x10000, 0x3ffff, 0x40000, 0xffffffff):
        pair.call("update_transform", rng.randrange(65536), BUFFER+513, offset)
        for cpu in pair.both:
            require(cpu.load(BUFFER+512, 1) == body[512:513] and
                    cpu.load(BUFFER+545, 1) == body[545:546], "One 32-byte directory entry")
    pair.call("update_read", BUFFER, 0x10000, 32, result=True)
    for align, length in product((1, 2, 4, 8, 16, 255), (0, 1, 255, 256, 257, 4095, 4096, 65535)):
        for cpu in pair.both:
            cpu.write(controller("update_alignment"), "B", align)
        rounded = pair.call("update_round", length, result=True)
        unit = {1: 256, 16: 4096}.get(align, 1)
        require(rounded == (length+unit-1) & -unit, "Partition alignment")

    for start, length in product((0, 0x100, 0xf00, 0x1000, 0x6100, 0xf000, 0xff00),
                                 (0, 1, 255, 256, 257, 4095, 4096, 0x3001, 65535, 65536, 0x23401)):
        pair.call("update_erase", BASE+start, length, budget=200000)
        events = pair.factory.events
        require(events == pair.rebuilt.events, f"NOR erase {start:#x} + {length:#x}")
        address = BASE + start
        for index, (kind, *args) in enumerate(events):
            if kind == "erase":
                require(events[index-1] == ("feed",) and args[1] == address, "Contiguous erasure")
                address += {204: 256, 200: 4096, 201: 65536}[args[0]]
        require(address == BASE+start+((length+255) & -256), "Full page count")

    # A sector prefix may yield before the first block. Inside an aligned
    # group only consecutive blocks or sectors are separated by a tick.
    page, sector, block, tick = 204, 200, 201, 1
    schedules = (
        (0xF000, 0x11000, (sector, tick, block)),
        (0xFF00, 0x1101, (page, sector, page)),
        (0, 0x22001, (block, tick, block, sector, tick, sector, page)),
        (0, 0xFFFF, (sector, tick) * 14 + (sector,) + (page,) * 16),
    )
    for status, (start, length, schedule) in product((0, 9), schedules):
        for cpu in pair.both:
            cpu.erase_status = status
        pair.call("update_erase", BASE + start, length, budget=200000)
        require(pair.factory.events == pair.rebuilt.events, "Update erase status handling")
        for cpu in pair.both:
            actual = tuple(e[1] for e in cpu.events if e[0] in ("erase", "delay"))
            require(actual == schedule, f"Erase schedule {start:#x} + {length:#x}, status {status}")
    # No page or sector alignment has been negotiated. A request must
    # halt before touching the flash or reporting a rounded length.
    for cpu in pair.both:
        def asserting(*_, machine=cpu):
            machine.terminated = True

        cpu.write(controller("update_alignment"), "B", 0)
        cpu.cpu.set_reg("icfg", 0x300)
        cpu.observe_call("cpu_assert_debug", asserting)
    pair.call("update_round", 257)
    for cpu in pair.both:
        require(cpu.terminated and not cpu.events and cpu.read(LOCK_DEPTH, "I") == (1,) and
                cpu.cpu.get_reg("icfg") == 0x100, "Unconfigured update alignment")
    return pair.results()


SESSION = 0x1A000
TARGET = 0x50000
CHIP = 0x4765
READY = SESSION + field("Update.ready")


def directory(name, start, size, *, last=0, flags=0, alignment=1):
    data = pack("<HIIBBH16s", 0, start, size, flags, alignment, last, name)
    return pack("<H", crc_hqx(data, 0))+data


def stored(entry, seed=0xffff):
    data = bytearray(entry)
    for pos in range(len(data)):
        data[pos] ^= seed & 255
        seed = ((seed << 1) ^ (0x1021 if seed & 0x8000 else 0)) & 65535
    return data


class Download(UpdatePort):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        # Leave breakpoint slots for the worker and semaphore handoff.
        for name in ("nor_invalidate", "nor_read_id", "strcmp", "strlen"):
            address = self.symbols[name]
            for pc in (address, address + 0x2000000):
                self.cpu.del_breakpoint(pc)
                del self.hooks[pc]
        self.messages = []
        self.replace_request = None
        self.reserved = None
        self.launched = None
        self.allocated = False
        self.fail = False
        self.root = (stored(directory(b"app_dir_head", BASE+32, BASE)) +
                     stored(directory(b"app_dir_head2", TARGET+32, TARGET)))
        self.write(at("boot_info", "map"), "I", BASE+32)
        self.write(at("boot_info", "chip_id"), "H", CHIP)
        self.store(MAPPED, stored(directory(b"active", 0x12340001, 0x2000)))
        for name, handler in (
                ("malloc", self.allocate), ("free", self.release), ("task_launch", self.launch),
                ("task_terminate", self.stop), ("task_post", self.post),
                ("timer_once", self.restart), ("semaphore_wait", self.wait)):
            self.hook(name, handler)
        self.receive = self.symbols["task_wait"]
        self.wait_addresses = (self.receive, self.receive+0x2000000)
        for address in self.wait_addresses:
            self.cpu.add_breakpoint(address)

    def nor_read(self, dst, address, size, _):
        self.events.append(("read", address, size))
        if address >= BASE:
            data = self.load(MAPPED + address - BASE, size)
        else:
            data = self.root[address:address+size].ljust(size, b"\xff")
        self.store(dst, data)
        return size

    def allocate(self, length, *_):
        require(not self.allocated and size("Update") + 512 <= length <= 2048, "Update allocation")
        self.events.append(("allocate", length))
        if self.fail:
            return 0
        if self.replace_request is not None:
            self.store(BUFFER, self.replace_request)
            self.replace_request = None
        self.allocated = True
        self.store(SESSION, b"\xaa"*length)
        return SESSION

    def release(self, address, *_):
        require(address == SESSION and self.allocated, "Update release")
        self.events.append(("free",))
        self.allocated = False

    def launch(self, entry, name, *_):
        require(entry == self.symbols["update_task"], "Update task entry")
        self.launched = (self.read(SESSION + field("Update.expected_crc"), "HI") +
                         self.read(SESSION + field("Update.capacity"), "H"))
        self.events.append(("launch", self.load(name, self.strlen(name))))

    def stop(self, name, *_):
        self.events.append(("stop", self.load(name, self.strlen(name))))

    def post(self, name, code, count, args):
        require(self.load(name, self.strlen(name)) == b"dw_update", "Update task name")
        require(count == (2 if not code else 0) and bool(args) == bool(count), "Task message")
        self.events.append(("post", code, count))
        payload = b""
        if count:
            # Serial downloads reach this frame through the ATT parser.
            # Only a direct submission starts at the test stack ceiling.
            require(args == self.cpu.get_reg("sp")+128, "Reserved words follow four scan records")
            payload = self.load(args, 8)
            if self.reserved is not None:
                require(args == self.call_stack - 44, "Reserved write words on the caller stack")
                require(payload == self.reserved, "Write preserves both reserved words")
        self.messages.append((code, payload))
        return 0

    def restart(self, arg, callback, ticks, _):
        require(callback == self.symbols["update_restart"], "Reset timer callback")
        self.events.append(("timer", arg, ticks))
        return 1

    def dispatch(self):
        """Use a separate stack while the caller waits for the update worker."""
        core = self.cpu
        saved = list(core.r)
        regs = {name: core.get_reg(name) for name in ("sp", "rets", "psr")}
        previous = core.pc
        core.pc = self.symbols["update_task"]
        core.set_reg("sp", self.call_stack)
        core.set_reg("rets", RETURN)
        while True:
            self.resume(core.pc, 300000, self.wait_addresses)
            if core.pc == RETURN or not self.messages:
                break
            # Saved return address and r4..r15, a 32-byte header and
            # the SDK inbox place the receive buffer 212 bytes below entry.
            require(core.r[0] == core.get_reg("sp") == self.call_stack - (13*4 + 32 + 128),
                    "Worker message frame")
            code, payload = self.messages.pop(0)
            self.write(core.r[0], "I", code)
            if payload:
                self.store(core.r[0]+4, payload)
            core.set_reg(0, 13)
            core.pc = core.get_reg("rets")
        require(not self.messages, "Worker exited with messages pending")
        for key, value in regs.items():
            core.set_reg(key, value)
        for i, value in enumerate(saved):
            core.set_reg(i, value)
        core.pc = previous

    def wait(self, address, timeout, *_):
        require(address == READY and not timeout, "Update wait")
        original = self.call_stack
        self.call_stack = 0x21000
        self.dispatch()
        self.call_stack = original
        # Execute the waiting side of the real semaphore once the worker posts.
        ret = self.cpu.get_reg("rets")
        self.cpu.add_breakpoint(ret)
        self.resume(self.cpu.pc, 10000, (ret,))
        self.cpu.del_breakpoint(ret)
        self.cpu.set_reg("rets", ret)


def image(length):
    head = stored(directory(b"app", 0x40, length), CHIP)
    volume = stored(directory(b"vm", 0x74000, 4096, last=1, flags=16, alignment=4), CHIP ^ 8)
    return bytes(head+volume)+Random(0x3B4E).randbytes(length-64)


class UpdatePair(KernelPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, ((CONTROLLER, size("Controller")),
                                    (SESSION, field("Update.accepted")),
                                    (SESSION + size("Update"), 1024),
                                    (MAPPED+TARGET-BASE, 0x2000)), Download)

    def submit(self, action, data, expected=0, *, length=None):
        for cpu in self.both:
            cpu.store(BUFFER, data)
            cpu.reserved = None
            if action == 2:
                # The caller saves nine registers, then reserves eight bytes
                # above its scan buffers. Neither application uses these
                # words for data. Vary them on every write to check that.
                cpu.reserved = Random(self.counts["update_submit"]).randbytes(8)
                cpu.store(cpu.call_stack - 44, cpu.reserved)
        if length is None:
            length = len(data)
        result = self.call("update_submit", action, BUFFER, length,
                           result=True, budget=100000)
        require(result == expected & 0xffffffff, f"Action {action} status {result:#x}")
        require(self.factory.events == self.rebuilt.events, f"Update action {action} effects")

    def begin(self, length, crc, capacity=512, expected=0):
        self.submit(1, pack("<IIH", length, crc, capacity), expected)

    def finish(self, *, notify=False):
        self.submit(3, b"")
        for cpu in self.both:
            if notify:
                # An alternate client can supply the optional callback
                # after the normal submission has cleared this field.
                begin_check = 0x1DF0402
                require(cpu.read(SESSION + field("Update.begin_check"), "I") == (0,),
                        "No callback by default")
                cpu.hook(begin_check, lambda *_, m=cpu: m.events.append(("begin_check",)))
                cpu.write(SESSION + field("Update.begin_check"), "I", begin_check)
            cpu.dispatch()
        self.check("update_task")
        require(self.factory.events == self.rebuilt.events, "Verification and activation")


def test_worker(elf, app):
    pair = UpdatePair(elf, app)
    pair.submit(2, b"absent", -1)
    pair.submit(3, b"")
    pair.submit(0, b"")
    for cpu in pair.both:
        cpu.fail = True
    pair.begin(256, 123, expected=1)
    for cpu in pair.both:
        cpu.fail = False
    pair.begin(TARGET-BASE+1, 123, expected=1)
    require(pair.factory.events[-1] == ("stop", b"dw_update"), "Reject oversized image")
    # Startup snapshots the request fields before allocation. The size
    # check after launch reads the caller's current length a second time.
    for cpu in pair.both:
        cpu.launched = None
        cpu.replace_request = pack("<IIH", TARGET-BASE+1, 0xBEEF, 736)
    pair.begin(256, 0xABCD1234, capacity=16, expected=1)
    for cpu in pair.both:
        require(cpu.launched == (0x1234, 256, 512), "Update request captured before allocation")
        require(not cpu.allocated, "Post-launch length check")
    valid_root = pair.factory.root
    for root in (bytes(512), bytes(65536)+valid_root, valid_root[:32], valid_root[32:]):
        for cpu in pair.both:
            cpu.root = root
        pair.begin(256, 123, expected=1)
        require(not pair.factory.allocated, "Both slot descriptions required")
    for cpu in pair.both:
        cpu.root = valid_root
        cpu.write(at("boot_info", "map"), "I", TARGET + 32)
    pair.begin(256, 123, 8)
    require(pair.factory.read(SESSION, "I") == (BASE+32,), "Select primary when running secondary")
    for cpu in pair.both:
        cpu.write(at("boot_info", "map"), "I", BASE + 32)
    pair.begin(256, 123, 8)
    pair.submit(2, bytes(513), -3)
    # The public API takes a full word. Its write helper only consumes
    # the low half of that argument and must copy exactly 256 bytes.
    pair.submit(2, bytes(256), length=0x10000 + 256)
    require(not pair.factory.allocated and
            pair.factory.read(READY + field("Queue.count"), "I") == (1,),
            "Invalid first header posts twice")
    for _ in range(2):
        require(pair.call("update_wait", result=True) == 1, "Error and timeout")
    require(pair.factory.events == [("delay", 2)]*101, "Acknowledgement timeout")

    # The 101st delay times out without sampling the ready flag again.
    for count, error, result in ((1, 0, 0), (100, 0, 0), (100, 255, 1), (101, 0, 1)):
        for cpu in pair.both:
            cpu.ack_after = count
            cpu.write(controller("update_result"), "B", error)
        require(pair.call("update_wait", result=True) == result, "Delayed reply")
        for cpu in pair.both:
            require(cpu.events == [("delay", 2)]*count, "Acknowledgement deadline")
            require(cpu.read(controller("update_ready"), "B") == (0,), "Ready flag consumed")

    for length, chunk, good in ((512, 512, False), (4134, 512, True), (2341, 768, True),
                               (5*512+1, 512, True)):
        data = image(length)
        pair.begin(length, crc_hqx(data, 0) ^ int(not good), chunk)
        require(pair.factory.read(SESSION, "III") == (TARGET+32, TARGET-BASE, TARGET),
                "Alternate image slot")
        for offset in range(0, length, chunk):
            pair.submit(2, data[offset:offset+chunk])
            require(pair.call("update_wait", result=True) == 0, "Chunk acknowledgement")
        require(pair.factory.load(MAPPED+TARGET-BASE+32, length) == data, "Image contents")
        pair.finish(notify=length == 4134)
        verification = [("post", 2, 0)]
        if length == 4134:
            verification.append(("begin_check",))
        for count, offset in enumerate(range(0, length, chunk), 1):
            verification.append(("feed",))
            verification.append(("read", TARGET+32+offset, min(length-offset, chunk)))
            if count % 6 == 0:
                verification.append(("delay", 1))
        require(pair.factory.events[:len(verification)] == verification, "Verification slices")
        require(pair.factory.read(controller("update_status"), "B") == (1 if good else 2,),
                "Image CRC status")
        if good:
            require(("timer", 0, 2000) in pair.factory.events, "Reset scheduled")
            require(("erase", 200, 0x74000) in pair.factory.events, "Partition erasure")
            header = stored(pair.factory.load(MAPPED+TARGET-BASE, 32))
            require(unpack_from("<HHI", header, 4) == (crc_hqx(data, 0), 0x1235, length),
                    "Committed image metadata")
        else:
            require(not pair.factory.allocated, "Failed image released")

    data = image(128)
    for cpu in pair.both:
        cpu.store(MAPPED, bytes([0xff])*32)
    pair.begin(len(data), crc_hqx(data, 0))
    pair.submit(2, data)
    pair.finish()
    require(not pair.factory.allocated and ("timer", 0, 2000) not in pair.factory.events,
            "No restart with a bad active header")
    return pair.results()
