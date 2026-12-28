"""Mass storage commands through the firmware task, EP1 and a memory disk."""

from collections import deque
from random import Random
from struct import pack, pack_into

from addresses import at, field, size
from board import CONTROLLER, POWER_CONTROL, controller
from context import JIFFIES
from kernel import RUNNING, SCHEDULER_WINDOWS
from machine import RETURN, require
from media import MASS_LOCK, SECTORS, STORAGE, TRANSFER, Media
from test_diff_device import HANDLE, READ as DEV_READ, WRITE as DEV_WRITE
from test_diff_endpoint import ADDRESS, COUNT, RX, STATE, TX
from test_diff_setup import REQUEST
from test_diff_usb import UsbCallbacks
from usb import COMMAND, DEVICE, INDEX, READ

DISK_SECTORS = 32
SECTOR_SIZE = 512
FIRST_SECTOR = 3
BANK_SIZE = 4 * SECTOR_SIZE
STOPPED = 0x1c800
TASK_STACK = 0x21000
OTHER_STORAGE = STORAGE + size("MassStorage")
OTHER_SECTORS = 0x1e000
SELECT, RELEASE, SECTORS_QUERY, ONLINE = 39, 40, 103, 108
# The context starts with the command block, which the status wrapper follows.
REPLY = field("MassStorage.reply")
RESIDUE = field("MassStorage.reply.residue")
STATUS = field("MassStorage.reply.status")
ERROR = field("MassStorage.error")
SENSE = field("MassStorage.sense")
MEDIA = field("MassStorage.media")
BANKS = field("MassStorage.buffer")


class Disk(Media):
    # The fixture puts both sector banks and the replacement media context
    # between the endpoint table and the end of the second sector buffer.
    ordered_windows = ((CONTROLLER, size("Controller")), (JIFFIES, 4),
                       (at("usb_bulk"), size("usb_bulk")),
                       (STATE, OTHER_SECTORS + 4096 - STATE), (TASK_STACK-112, 64))

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.disk = bytearray(Random(0x1E00FBE).randbytes(DISK_SECTORS * SECTOR_SIZE))
        self.short = False
        self.failed_capacity = False
        self.replace_at = None
        self.watch = None
        self.out = deque()
        self.ready = False
        self.hook(DEV_READ, self.read_sectors)
        self.hook(DEV_WRITE, self.write_sectors)
        self.hook(0x1127f0, lambda state, *_: self.events.append(("boot", state)))
        self.write(STORAGE + MEDIA, "I", HANDLE)
        self.write(REQUEST, "BBHHH", 0xa1, 254, 0, 0, 1)
        self.call("mass_setup", DEVICE, REQUEST)
        self.call("mutex_create", MASS_LOCK)
        self.call("semaphore_create", STOPPED, 0)
        wait = self.symbols["application_wait"]
        self.stops = (wait, wait+0x2000000)
        for pc in self.stops:
            self.cpu.add_breakpoint(pc)
        self.cpu.set_reg("sp", TASK_STACK)
        self.cpu.set_reg("rets", RETURN)
        self.cpu.pc = self.symbols["mass_task"]
        self.resume(self.cpu.pc, 3000, self.stops)

    def observe(self, address, fmt, target):
        self.observe_state(lambda: self.read(address, fmt), target)

    def observe_state(self, sample, target):
        self.watch = (sample, target)
        self.states = [sample()]

    def write_state(self):
        owner, = self.read(controller("mass_transfer.task"), "I")
        return owner, *self.read(STORAGE + STATUS, "BB")

    def run(self, count):
        if self.watch is None:
            return super().run(count)
        sample, target = self.watch
        steps = super().run(1)
        state = sample()
        if state != self.states[-1]:
            self.states.append(state)
            if state == target:
                self.watch = None
        return steps

    def replace_storage(self, stage):
        if self.replace_at != stage:
            return
        self.replace_at = None
        self.store(OTHER_STORAGE, self.load(STORAGE, size("MassStorage")))
        self.write(OTHER_STORAGE + REPLY, "I", 0)
        self.write(OTHER_STORAGE + SENSE, "BBB", 5, 0x24, 1)
        self.write(OTHER_STORAGE + BANKS, "I", OTHER_SECTORS)
        self.write(controller("mass"), "I", OTHER_STORAGE)

    def fill(self, dst, value, size, unused):
        if dst == STORAGE and size == REPLY:
            self.events.append(("clear command", self.read(dst, "I")[0]))
            self.replace_storage("clear")
        if size == 18:
            require(dst == TASK_STACK - 46, "Sense buffer on the worker stack")
            self.replace_storage("sense")
        return super().fill(dst, value, size, unused)

    def copy(self, dst, src, size, unused):
        result = super().copy(dst, src, size, unused)
        if dst == STORAGE and size == REPLY:
            self.replace_storage("command")
        return result

    def control(self, device, command, arg, _):
        self.replace_storage(command)
        if command not in (SELECT, RELEASE, SECTORS_QUERY):
            return super().control(device, command, arg, _)
        require(device == HANDLE, "Block device")
        self.events.append(("control", command))
        if command == SECTORS_QUERY:
            self.events.append(("sector query", TASK_STACK - arg))
            self.write(arg, "I", DISK_SECTORS)
            return int(self.failed_capacity)
        return 0

    def read_sectors(self, device, buffer, count, start):
        self.replace_storage("read")
        require(device == HANDLE and start+count <= DISK_SECTORS, "Disk read")
        self.events.append(("read", buffer, count, start))
        self.store(buffer, bytes(self.disk[start*512:(start+count)*512]))
        return max(0, count-int(self.short))

    def write_sectors(self, device, buffer, count, start):
        self.replace_storage("write")
        require(device == HANDLE and start+count <= DISK_SECTORS, "Disk write")
        self.events.append(("write", buffer, count, start))
        self.disk[start*512:(start+count)*512] = self.load(buffer, count*512)
        return max(0, count-int(self.short))

    def mmio(self, address, width, write, value):
        if write and address == COUNT + 4:
            self.replace_storage("transmit")
        if address == POWER_CONTROL and width == 4:
            if not write:
                return 0xa500
            self.events.append(("reset", value))
            self.terminated = True
            self.cpu.set_limit(self.cpu.steps + 4)
            return
        if address == COMMAND and not write and self.pending:
            reg = self.pending >> 8 & 63
            if reg == 9 and not self.pending & READ and self.pending & 2:
                self.replace_storage("enable RX")
            if (self.replace_at == "stall" and self.usb.get(INDEX) == 1
                    and not self.pending & READ
                    and (reg, self.pending & 255) in ((TX, 0x10), (RX, 0x20))):
                self.events.append(("stall", reg, self.write_state()))
                self.replace_storage("stall")
            if self.usb.get(INDEX) == 1 and reg == RX:
                if self.pending & READ and not self.ready:
                    if self.out:
                        self.ready = True
                        packet = self.out.popleft()
                        self.store(self.regs[ADDRESS+8], packet)
                        self.usb.update({(1, RX): 1, (1, RX+1): 0,
                                         (1, RX+2): len(packet), (1, RX+3): 0})
                    else:
                        self.usb[1, RX] = 0
                        self.write(JIFFIES, "I", self.read(JIFFIES, "I")[0]+1)
                if not self.pending & READ and self.pending & 0x10:
                    self.ready = False
        return super().mmio(address, width, write, value)

    def submit(self, cbw, payload, *, split=0, message=0x81, kind=0x100000, result=13):
        self.events.clear()
        self.packets.clear()
        self.out.clear()
        self.ready = False
        if split:
            self.out.extend((cbw[:split], cbw[split:]))
        elif cbw:
            self.out.append(cbw)
        self.out.extend(payload[i:i+64] for i in range(0, len(payload), 64))
        c = self.cpu
        require(c.pc in self.stops, "Mass task is not waiting")
        require(c.r[0] == TASK_STACK - 112, "Mass task inbox")
        self.write(c.r[0], "III", kind, message, STOPPED)
        c.set_reg(0, result)
        c.pc = c.get_reg("rets")
        self.resume(c.pc, 400000, self.stops)


def create(elf, app):
    return UsbCallbacks(elf, app, ((CONTROLLER, size("Controller")),
                                   (STORAGE, size("MassStorage")), (SECTORS, 4096),
                                   (STATE, size("UsbEndpoints")),
                                   (at("usb_bulk"), size("usb_bulk")), (JIFFIES, 4),
                                   (STOPPED, size("Queue")), *SCHEDULER_WINDOWS), Disk)


def test_scsi(elf, app):
    pair = create(elf, app)
    seq = 0

    def command(op, length=0, *, flags=0x80, option=0, count=0, payload=b"", valid=True,
                split=0):
        nonlocal seq
        seq += 1
        cdb = bytearray(16)
        cdb[0], cdb[4] = op, option
        if op in (0x28, 0x2a):
            pack_into(">I", cdb, 2, FIRST_SECTOR)
            pack_into(">H", cdb, 7, count)
        cbw = pack("<4sIIBBB16s", b"USBC" if valid else b"bad!", seq, length, flags, 0, 10, cdb)
        for cpu in pair.both:
            cpu.submit(cbw, payload, split=split)
        try:
            pair.check("SCSI command")
        except AssertionError as error:
            raise AssertionError(f"{op=:#x} {length=} {count=} {seq=}") from error
        a, b = pair.both
        require(a.packets == b.packets, f"SCSI {op:#x} data or status")
        require(a.disk == b.disk and a.out == b.out, "Sectors or consumed USB packets")
        if valid:
            require(len(a.packets[-1]) == 13 and a.packets[-1][:8] == b"USBS"+pack("<I", seq),
                    "Command status wrapper")
        return b"".join(a.packets[:-1])

    # USB and media operations can replace the active disk context.
    # Distinct banks expose which context supplies the next transfer.
    pair.windows = (*pair.windows, (OTHER_STORAGE, size("MassStorage")), (OTHER_SECTORS, 4096))
    for stage, op in (
        ("clear", 0x12), ("command", 0x12), ("enable RX", 0x12), ("sense", 3),
        ("transmit", 3), ("transmit", 0x12), ("transmit", 0x1a),
        ("transmit", 0x23), ("transmit", 0x25), (ONLINE, 0),
        (SECTORS_QUERY, 0x23), (SECTORS_QUERY, 0x25),
        (SELECT, 0x28), (RELEASE, 0x28), (ONLINE, 0x28), ("read", 0x28), ("transmit", 0x28),
        (SELECT, 0x2a), (RELEASE, 0x2a), (ONLINE, 0x2a), ("write", 0x2a),
    ):
        for cpu in pair.both:
            cpu.write(controller("mass"), "I", STORAGE)
            cpu.write(STORAGE, "I", 0xdeadbeef)
            cpu.replace_at = stage
        if op == 0x28:
            command(op, 2560, count=5)
        elif op == 0x2a:
            command(op, 2560, count=5, flags=0, payload=bytes(2560))
        else:
            command(op, 36)
        require(pair.factory.replace_at is None, f"Disk replacement at {stage}")
        require(("clear command", 0) in pair.factory.events, "Clear command signature before fill")
        require(pair.factory.read(OTHER_STORAGE + REPLY, "I") == (0x53425355,), "Status owner")
    for cpu in pair.both:
        cpu.write(controller("mass"), "I", STORAGE)

    # Replace the storage context at the endpoint halt. REQUEST SENSE
    # with a zero transfer length stalls before marking failure. The
    # common error handler publishes failure to both sides of the switch.
    for op, length, count, error in ((3, 0, 0, 2), (0x25, 8, 0, 15),
                                     (0x28, 512, 1, 3), (0x2a, 512, 1, 3)):
        for cpu in pair.both:
            cpu.write(controller("mass"), "I", STORAGE)
            cpu.write(STORAGE + STATUS, "BB", 0x55, 0xaa)
            cpu.write(controller("mass_transfer.task"), "I", 0)
            cpu.write(JIFFIES, "I", 100)
            cpu.usb[1, TX] = 0
            cpu.online = False
            cpu.replace_at = "stall"
        command(op, length, flags=0 if op == 0x2a else 0x80, count=count,
                payload=bytes(length) if op == 0x2a else b"")
        for cpu in pair.both:
            status = 0x55 if op == 3 else 1
            owner = cpu.read(RUNNING, "I")[0] + field("Task.name") if count else 0
            endpoint = RX if op == 0x2a else TX
            require(("stall", endpoint, (owner, status, 0xaa)) in cpu.events,
                    f"SCSI {op:#x} owner and status at stall")
            residue = 0 if op == 0x2a else length
            require(cpu.read(STORAGE + RESIDUE, "IBB") == (residue, status, 0xaa),
                    "Original context after stall")
            require(cpu.read(OTHER_STORAGE + RESIDUE, "IBB") == (0, 1, error),
                    "Replacement context after stall")
            # Only the initial READ(10) failure keeps the owner.
            kept = owner if op == 0x28 else 0
            require(cpu.read(controller("mass_transfer.task"), "I") == (kept,),
                    "Transfer owner after stall")
            cpu.write(controller("mass"), "I", STORAGE)
            cpu.online = True

    # Watch the ready bit, completion count and transfer direction at
    # instruction boundaries. Start with an unfinished opposite transfer.
    for op, previous, current in ((0x28, 0x83, 0x80), (0x2a, 0x82, 0x81)):
        for cpu in pair.both:
            cpu.write(TRANSFER, "B", previous)
            cpu.write(controller("mass_transfer.transferred"), "I", 512)
            cpu.observe(TRANSFER, "B15xI", (current, 0))
        command(op)
        expected = [(previous, 512), (previous & ~2, 512), (previous & ~2, 0), (current, 0)]
        for cpu in pair.both:
            require(cpu.states == expected, f"Transfer setup order {cpu.states}")

    # PREVENT REMOVAL clears the previous status before rejecting the
    # unsupported option. Watch the status byte and adjacent error byte.
    for cpu in pair.both:
        cpu.write(STORAGE + STATUS, "BB", 1, 15)
        cpu.observe(STORAGE + STATUS, "BB", (1, 2))
    command(0x1e, option=1)
    for cpu in pair.both:
        require(cpu.states == [(1, 15), (0, 15), (0, 2), (1, 2)], f"Removal status {cpu.states}")

    # VERIFY leaves the error byte intact. The common status path
    # translates recognized errors into key, code and qualifier in order.
    sense = {0: (0, 0), 2: (5, 0x24), 3: (3, 3), 5: (2, 0x3a), 6: (11, 0x20), 15: (2, 0x3a)}
    for error in (0, 1, 2, 3, 4, 5, 6, 7, 15, 255):
        prior = (0xa3, 0xa4, 0xa5)
        for cpu in pair.both:
            cpu.write(STORAGE + ERROR, "4B", error, *prior)
            if error in sense:
                cpu.observe(STORAGE + SENSE, "3B", (*sense[error], 0))
        command(0x2f)
        for cpu in pair.both:
            if error in sense:
                key, code = sense[error]
                require(cpu.states == [prior, (key, *prior[1:]), (key, code, prior[2]),
                                       (key, code, 0)],
                        f"Sense update {error}: {cpu.states}")
            else:
                require(cpu.read(STORAGE + SENSE, "3B") == prior, "Unmapped sense code")

    command(0, valid=False)
    for op in range(0xfb):
        command(op, 36)
    for online in (True, False):
        for cpu in pair.both:
            cpu.online = online
        for op in (0, 3, 0x12, 0x1a, 0x1b, 0x1e, 0x23, 0x25, 0x2f, 0xfe, 0xff):
            for length in (0, 1, 8, 12, 18, 36, 64):
                command(op, length, flags=0, option=length & 1)
    for cpu in pair.both:
        cpu.online = True
        cpu.write(STORAGE + field("MassStorage.ejected"), "B", 0)
    require(command(0x25, 8) == pack(">II", DISK_SECTORS-1, SECTOR_SIZE), "Capacity")
    # The command reader accumulates bytes across ordinary RX packets.
    # Exercise splits inside the signature, tag, transfer length and CDB.
    inquiry = command(0x12, 36)
    for split in (1, 3, 4, 5, 8, 10, 12, 15, 16, 30):
        require(command(0x12, 36, split=split) == inquiry, "Split command block")
    cbw = pack("<4sIIBBB16s", b"USBC", 1, 36, 0x80, 0, 6, b"\x12")
    for length in (0, 1, 4, 15, 30):
        for cpu in pair.both:
            cpu.submit(cbw[:length], b"")
            require(not cpu.packets and not cpu.out, "Incomplete command timed out")
        pair.check("Incomplete command")

    rng = Random(0x1E01232)
    start = FIRST_SECTOR * SECTOR_SIZE
    # Bulk writes use a separate, fixed-size packet loop. It compares
    # signed ticks against a deadline nine ticks ahead for a single sector.
    for now, expired in ((0x7ffffff6, False), (0x7ffffff7, True),
                         (0x80000000, False), (0xfffffffa, False)):
        data = rng.randbytes(SECTOR_SIZE)
        for cpu in pair.both:
            cpu.write(JIFFIES, "I", now)
        before = bytes(pair.factory.disk)
        command(0x2a, len(data), flags=0, count=1, payload=data)
        if expired:
            require(bytes(pair.factory.disk) == before and len(pair.factory.out) == 8,
                    "Signed bulk deadline expired before reading the first packet")
        else:
            require(not pair.factory.out and pair.factory.disk[start:start + SECTOR_SIZE] == data,
                    "Bulk write before deadline")

    # A failed sector-buffer allocation leaves the storage context in
    # place. Model a command arriving before teardown, with no media.
    # The worker drains all eight EP1 packets without copying to RAM.
    before = bytes(pair.factory.disk)
    banks = {cpu: (cpu.load(0, SECTOR_SIZE), cpu.load(SECTORS, SECTOR_SIZE)) for cpu in pair.both}
    for cpu in pair.both:
        cpu.write(STORAGE + MEDIA, "I", 0)
        cpu.write(STORAGE + BANKS, "I", 0)
        cpu.write(JIFFIES, "I", 100)
    command(0x2a, SECTOR_SIZE, flags=0, count=1, payload=bytes([0xA5])*SECTOR_SIZE)
    for cpu in pair.both:
        require(not cpu.out and not cpu.ready, "Discard unbuffered OUT packets")
        require(cpu.read(controller("mass_transfer.transferred"), "I") == (SECTOR_SIZE,),
                "Complete discarded sector")
        require((cpu.load(0, SECTOR_SIZE), cpu.load(SECTORS, SECTOR_SIZE)) == banks[cpu],
                "Neither low RAM nor the old sector buffer receives the discarded packets")
        require(cpu.read(STORAGE + RESIDUE, "IBB") == (0, 1, 3), "No medium after the data phase")
        require(cpu.disk == before and not any(event[0] == "write" for event in cpu.events),
                "No media write without a sector buffer")
        cpu.write(STORAGE + MEDIA, "I", HANDLE)
        cpu.write(STORAGE + BANKS, "I", SECTORS)

    # WRITE(10) keeps the task name published until the CSW and error
    # byte have been updated. Exhausting the residue only changes status.
    for reason in ("no residue", "timeout", "offline", "short write"):
        error = 0xaa if reason == "no residue" else 3
        for cpu in pair.both:
            cpu.write(JIFFIES, "I", 100)
            cpu.write(STORAGE + STATUS, "BB", 0x55, 0xaa)
            cpu.write(controller("mass_transfer.task"), "I", 0)
            cpu.short = reason == "short write"
            cpu.online = reason != "offline"
            cpu.observe_state(cpu.write_state, (0, 1, error))
        length = 0 if reason == "no residue" else SECTOR_SIZE
        data = b"" if reason == "timeout" else bytes(length)
        command(0x2a, length, flags=0, count=1, payload=data)
        for cpu in pair.both:
            owner = cpu.read(RUNNING, "I")[0] + field("Task.name")
            expected = [(0, 0x55, 0xaa), (owner, 0x55, 0xaa), (owner, 1, 0xaa)]
            if reason != "no residue":
                expected.append((owner, 1, 3))
            expected.append((0, 1, error))
            require(cpu.states == expected, f"WRITE(10) cleanup on {reason}: {cpu.states}")
            cpu.short = False
            cpu.online = True

    # Missing packets abort only the unfinished bank. A completed first
    # bank has already reached the disk when the second bank times out.
    for count, packets in ((1, 1), (1, 7), (5, 31), (5, 32), (5, 39)):
        for cpu in pair.both:
            cpu.write(JIFFIES, "I", 100)
        data = rng.randbytes(packets * 64)
        expected = bytearray(pair.factory.disk)
        if len(data) >= BANK_SIZE:
            expected[start:start + BANK_SIZE] = data[:BANK_SIZE]
        command(0x2a, count * SECTOR_SIZE, flags=0, count=count, payload=data)
        require(pair.factory.disk == expected and not pair.factory.out, "Incomplete bulk write")
    for count in (0, 1, 2, 3, 4, 5, 8, 9):
        data = rng.randbytes(512*count)
        command(0x2a, len(data), flags=0, count=count, payload=data)
        require(command(0x28, len(data), count=count) == data, "Block round trip")
    for op in (0x28, 0x2a):
        for length in (0, 1, 512, 2560):
            command(op, length, count=5)
    for cpu in pair.both:
        cpu.short = True
        cpu.failed_capacity = True
    # The device supplies a count even with a failing return code.
    # READ CAPACITY sends that word unconverted and without subtracting one.
    require(command(0x25, 8) == pack("<I", DISK_SECTORS) + pack(">I", SECTOR_SIZE),
            "Failed capacity query")
    require(("sector query", 20) in pair.factory.events, "Capacity result slot")
    require(command(0x23, 12) == pack(">III", 8, DISK_SECTORS, 0x02000200),
            "Failed format capacity query")
    require(("sector query", 16) in pair.factory.events, "Format capacity result slot")
    command(0x28, 2560, count=5)
    command(0x2a, 512, flags=0, count=1, payload=bytes(512))
    for cpu in pair.both:
        cpu.online = False
    command(0x28, 512, count=1)
    command(0x2a, 512, flags=0, count=1, payload=bytes(512))
    for args in (dict(message=0), dict(kind=0), dict(result=22)):
        for cpu in pair.both:
            cpu.submit(None, b"", **args)
        pair.check("Ignored message")
    for cpu in pair.both:
        delay = cpu.symbols["task_delay"]
        cpu.stops += (delay, delay+0x2000000)
        for pc in cpu.stops[-2:]:
            cpu.cpu.add_breakpoint(pc)
        cpu.submit(None, b"", message=0x82)
        require(cpu.cpu.pc in cpu.stops[-2:] and cpu.cpu.r[0] == 10000, "Worker delay")
        require(cpu.read(STOPPED + field("Queue.count"), "I") == (1,),
                "USB stop acknowledged")
        # The task can wake before termination. It sleeps again without
        # posting another completion or accepting another command.
        cpu.cpu.pc = cpu.cpu.get_reg("rets")
        cpu.resume(cpu.cpu.pc, 1000, cpu.stops)
        require(cpu.cpu.pc in cpu.stops[-2:] and cpu.cpu.r[0] == 10000, "Remain stopped")
        require(cpu.read(STOPPED + field("Queue.count"), "I") == (1,),
                "No duplicate stop acknowledgement")
    pair.check("Stop USB mass task")
    counts, coverage = pair.results()
    # End each service request at the first simulated CPU reset.
    for op in range(0xfb, 0xfe):
        pair = create(elf, app)
        for cpu in pair.both:
            cpu.submit(pack("<4sIIBBB16s", b"USBC", op, 0, 0, 0, 10, bytes([op])), b"")
            require(cpu.terminated and cpu.events[-2:] == [("boot", 2), ("reset", 0xa510)],
                    "Service boot request")
        pair.check("SCSI reset")
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)
    return counts, coverage
