"""Observe packets at the host/controller callback in each firmware."""

import random
from pathlib import Path

from board import Board, CONTROLLER, HCI_SEND
from controller_start import GROUP, H4, bind_workers, check_transport
from diff_kernel import KernelPair
from diff_memory import MemoryPair
from machine import FLASH, require

CREATE_CONNECTION, COMMANDS = 0x1E14474, 0x1E146E4
DESCRIPTOR, FORMAT, DATA = 0x18000, 0x18010, 0x18100
COMMAND_MEMORY, COMMAND_BYTES = 0xE5AC, 512
COMMAND_TAIL = bytes(range(256)) * 8


def linked_formats(symbols):
    """Translate named constants only for the independently linked image."""
    addresses = {}
    layout = Path(__file__).resolve().parent / "factory/layout.map"
    for line in layout.read_text().splitlines():
        if line.startswith("0x"):
            origin, _, section, _ = line.split()
            name = section.removeprefix(".rodata.")
            if section.startswith(".rodata.") and name in symbols:
                addresses[int(origin, 16)] = symbols[name]
    return addresses


class CommandSource(Board):
    # Observe byte reads from the live peer address and descriptor inputs.
    ordered_windows = ((CONTROLLER + 624, 8), (DATA, 32))


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 680), (0xE578, 4), (DESCRIPTOR, 1024)), CommandSource)
    for machine in pair.both:
        machine.write(0xE578, "I", 0)
    pair.call("hci_set_sender", 0x1E18164, HCI_SEND)
    rng = random.Random(0x1E17C10)

    def send(name, pc, *values, linked=None):
        if linked is None or linked == values[0]:
            size = pair.call(name, pc, *values, result=True)
        else:
            size = pair.factory.call(pc, *values)
            actual = pair.rebuilt.call(name, linked, *values[1:])
            require(size == actual, "Relocated HCI command length")
            pair.check(name)
        packets = pair.factory.events
        require(packets == pair.rebuilt.events and len(packets) == 1, f"{name} HCI packet")
        tag, kind, data = packets[0]
        require((tag, kind, len(data), data[2]) == ("hci", 1, size, size-3), name)
        return data

    for mode in range(256):
        content = rng.randbytes(680)
        for machine in pair.both:
            machine.store(CONTROLLER, content)
            machine.write(CONTROLLER+92, "B", mode)
        data = send("bluetooth_connect", 0x1E04A2E)
        require(data[3:9] == content[626:632][::-1], "Peer address")
        parameters = {15: "18cc 0100 33e4 01", 19: "1833 0000 0000 01"}
        require(data[9:] == bytes.fromhex(parameters.get(mode, "0633 0000 0000 01")),
                "Mode-specific packet types and clock offset")
        data = send("bluetooth_disconnect", 0x1E01D38)
        require(data[3:] == bytes((content[88], 0, 0x13)), "Disconnect parameters")

    for machine in pair.both:
        machine.store(DATA, bytes(range(256)) + bytes(256))
    relocated = pair.relocated
    addresses = linked_formats(pair.rebuilt.symbols) if relocated else {}
    for pc in (CREATE_CONNECTION, *range(COMMANDS, COMMANDS+39*8, 8)):
        opcode, fields = pair.factory.read(pc, "HxxI")
        length = pair.factory.strlen(fields)
        text = pair.factory.load(fields, length+1)
        descriptor = text[:-1].decode()
        base = CREATE_CONNECTION if pc == CREATE_CONNECTION else COMMANDS
        linked = addresses[base] + (pc-base) if relocated else pc
        require(pair.rebuilt.load(linked, 4) == pair.factory.load(pc, 4), "HCI opcode and padding")
        pointer, = pair.rebuilt.read(linked+4, "I")
        if relocated and not length:
            # The linker pools the empty format with the terminator of
            # the diagnostic string. Check its owner and every alias.
            require(FLASH+6 <= pointer < pair.rebuilt.flash_code_end and
                    pair.rebuilt.load(pointer-6, 7) == pair.factory.load(fields-6, 7) == b"(null)\0",
                    "Pooled empty HCI format")
            addresses.setdefault(fields, pointer)
        require(pointer == addresses.get(fields, fields), "HCI descriptor address")
        require(pair.rebuilt.load(pointer, length+1) == text, "HCI descriptor contents")
        # A variable field uses the current descriptor's explicit count.
        for i, token in enumerate(descriptor):
            if token in "VXZ":
                require(any(t in "LY" for t in descriptor[:i]), "Variable field needs a count")
        values = [DATA if token in "BDENPVXZ" else 31 if token == "L" else rng.getrandbits(32)
                  for token in descriptor]
        data = send("hci_command", 0x1E17C10, pc, *values, linked=linked)
        require(int.from_bytes(data[:2], "little") == opcode, "HCI opcode")

    def custom(fields, *words):
        for machine in pair.both:
            machine.write(DESCRIPTOR, "II", 0xFC01, FORMAT)
            machine.store(FORMAT, fields.encode() + b"\0")
        return send("hci_command", 0x1E17C10, DESCRIPTOR, *words)

    require(custom("2H", 0x3344, 0xABCD)[3:] == bytes.fromhex("4433 cdab"),
            "Command words and unmasked handles")
    # Both pointer arguments can start at any byte. Only B reverses
    # its contents, while P always contributes the full 16-byte block.
    for start in range(4):
        data = custom("B1P", DATA+start, 4, DATA+start+6)
        address = bytes(range(start, start+6))
        block = bytes(range(start+6, start+22))
        require(data[3:] == address[::-1]+b"\x04"+block, "HCI address and fixed block")

    for n in (0, 1, 2, 4, 8, 16, 32, 63):
        packet = custom("YX", n, DATA)
        require(packet == bytes([1, 0xFC, 1+4*n, n]) + bytes(range(4*n)),
                "HCI header and word array through byte 255")
        custom("LZV", n, DATA, DATA+32)
        custom("LX", n, DATA)
        if n <= 16:
            data = custom("LXV", n, DATA, DATA+64)
            require(data[3:] == bytes(range(4*n))+bytes(range(64, 64+4*n)),
                    "Word count becomes a byte count for the following field")
        custom("DYV?H", DATA, n, DATA+8, 0x4321)
    for n in (0, 1, 13, 247, 248, 249, 255, 512):
        for machine in pair.both:
            machine.store(DATA, b"x"*n + b"\0")
        data = custom("N", DATA)
        require(data[3:] == (b"x"*n)[:248].ljust(248, b"\0"), "HCI local name")
    pair.call("hci_send_acl", 0x1E17E94, DATA, 64)
    require(pair.factory.events == pair.rebuilt.events == [("hci", 2, b"x"*64)], "ACL data")
    # Test the callback ABI without reading a payload for the large lengths.
    for cpu in pair.both:
        cpu.hook(HCI_SEND, lambda kind, pointer, size, _, cpu=cpu:
                 cpu.event("acl", kind, pointer, size))
    for length in (0, 1, 255, 256, 0x7fff, 0x8000, 0xffff):
        pair.call("hci_send_acl", 0x1E17E94, DATA, length)
        require(pair.factory.events == pair.rebuilt.events == [("acl", 2, DATA, length)],
                "Unsigned ACL length at the transport callback")
    return pair.results()


class TransportPair(MemoryPair):
    """Compare the H4 interface and resolve its single caller-owned pointer."""

    table = H4
    pointer = 0xE570

    def __init__(self, elf, app, windows, model):
        super().__init__(elf, app, windows, model)
        self.linked = check_transport(self)

    def attach(self):
        self.factory.write(self.pointer, "I", self.table)
        self.rebuilt.write(self.pointer, "I", self.linked)


def launch_hci_task(pair, *, controller=False):
    if controller:
        original, symbol, name = 0x1E1645E, "controller_name", b"btctrler\0"
    else:
        original, symbol, name = 0x1E1486C, "stack_name", b"btstack\0"
    require(pair.factory.load(original, len(name)) ==
            pair.rebuilt.load(pair.rebuilt.symbols[symbol], len(name)) == name, "HCI task name")
    pair.call("task_launch", 0x1E29986, 0x1DF0000, pair.address(original, symbol))


def compare_transport(elf, app):
    from diff_tasks import boot

    pair = boot(elf, app, pair_type=TransportPair)
    host, pool, message = 0x18600, 0x18700, 0x18900
    pair.windows += ((pair.pointer, 4), (CONTROLLER+504, 8), (DESCRIPTOR, 0xA00))
    launch_hci_task(pair)
    pair.call("buffer_init", 0x1E2AFD6, pool, 512, result=True)
    for machine in pair.both:
        machine.write(CONTROLLER+508, "I", host)
        machine.write(host, "III", pool, pool, 1)
        machine.store(DATA, bytes(range(256)))
        machine.store(FORMAT, b"12lB\0")
    for stock, linked in ((0, 0), (DESCRIPTOR, DESCRIPTOR), (pair.table, pair.linked)):
        pair.factory.write(pair.pointer, "I", stock)
        pair.rebuilt.write(pair.pointer, "I", linked)
        pair.call("transport_send", 0x1E17EA4, 2, DATA, 0x11234)
    pair.call("task_wait", 0x2646, message, result=True)
    require(pair.factory.read(message, "3I") == (0x400002, DATA, 0x1234), "Host ACL message")
    # The on-chip H4 transport reports zero readiness even after
    # sending an ACL message. Closing it leaves the callback table bound.
    close, can_send = pair.factory.read(pair.table+12, "I4xI")
    for kind in (1, 2, 4, 255):
        require(pair.call("h4_can_send", can_send, kind, result=True) == 0,
                f"H4 readiness for type {kind}")
    require(pair.call("h4_close", close, result=True) == 0, "H4 close")
    require(pair.factory.read(pair.pointer, "I") == (pair.table,), "H4 table after close")
    for kind in (0, 1, 3, 5, 255):
        pair.call("h4_write", 0x1E18172, kind, DATA, 12, result=True)

    def check_event(packet):
        pair.call("task_wait", 0x2646, message, result=True)
        require(pair.factory.read(message, "I") == (0x400001,), "Host event message")
        event = pair.call("buffer_pop", 0x1E2B12A, pool, result=True)
        require(pair.factory.load(event, 1+len(packet)) == bytes([len(packet) & 255])+packet,
                "HCI queue length and payload")
        pair.call("buffer_release", 0x1E2AD56, event)

    for count in (0, 1, 5, 16, 127, 244, 248):
        for sender in ('hci_event', 'lmp_emit_event', 'hci_command_complete'):
            args = (FORMAT, 0xA5, 0x1234, count, DATA)
            if sender == "hci_command_complete":
                pair.call(sender, 0x1E17FEA, 0x2016, *args)
                packet = bytes([14, count+7, 1, 0x16, 0x20])
            else:
                pair.call(sender, 0x1E17EB8 if sender == "hci_event" else 0x1E1CAFC, 0xFF, *args)
                packet = bytes([0xFF, count+4])
            packet += bytes([0xA5, 0x34, 0x12, count]) + bytes(range(count))
            check_event(packet)
    # The generic event has room for a full 255-byte parameter block.
    pair.call("hci_event", 0x1E17EB8, 0xFF, FORMAT, 0xA5, 0x1234, 251, DATA)
    check_event(bytes([0xFF, 255, 0xA5, 0x34, 0x12, 251])+bytes(range(251)))
    for mode, handle, interval in ((0, 0x42, 0), (2, 0xEFF, 800)):
        pair.call("mode_change", 0x1E1CB2E, mode, handle, interval)
        check_event(bytes([20, 6, 0]) + handle.to_bytes(2, "little") + bytes([mode]) +
                    interval.to_bytes(2, "little"))
    pair.windows += ((0x4D58, 160),)
    for cpu in pair.both:
        cpu.write(0x4D60, "BxxxB", 1, 2)
        cpu.write(DATA, "H", 0xF123)
    pair.call("hci_init_version", 0x1E17FDC)
    require(pair.factory.read(0x4D60, "BxxxB") == (10, 10), "HCI version")
    total = 0
    for offset in (0, 1, 4, 64, 250):
        pair.call("hci_set_address", 0x1E20B36, DATA+offset)
        addr = pair.factory.load(DATA+offset, 6)
        total = (total+sum(addr)) & 255
        require(pair.factory.load(0x4DCA, 7) == bytes([total])+addr, "Local address")

    for opcode in (*range(0x1400, 0x140B), 0x1001, 0x1005):
        if opcode >> 10 == 5:
            handled = pair.call("hci_read_status", 0x1E20ABC, opcode, DATA, result=True)
        else:
            handled = pair.call("hci_read_buffers", 0x1E20A8A, opcode, result=True)
        require(handled == (opcode in (0x1403, 0x1405, 0x1406, 0x1408, 0x1005)),
                "HCI command routing")
        payload = {0x1403: b"\x23\x01\x64", 0x1405: b"\x23\x01\x00",
                   0x1005: bytes.fromhex("8002 40 0a00 0800")}.get(opcode)
        if payload:
            pair.call("task_wait", 0x2646, message, result=True)
            event = pair.call("buffer_pop", 0x1E2B12A, pool, result=True)
            packet = bytes([14, len(payload)+4, 1]) + opcode.to_bytes(2, "little") + b"\0" + payload
            require(pair.factory.load(event+1, len(packet)) == packet, "Controller reply")
            pair.call("buffer_release", 0x1E2AD56, event)
        else:
            require(not pair.call("buffer_pop", 0x1E2B12A, pool, result=True), "Silent command")
    return pair.results()


def start_controller(elf, app):
    from diff_tasks import TASK_WINDOWS
    from controller_start import prepare_controller
    from storage import Storage

    class Controller(Storage):
        def __init__(self, **options):
            super().__init__(seed=False, **options)
            self.start_stacks()

    windows = (*TASK_WINDOWS, (GROUP, 24), (0xE570, 56),
               (0xE5A8, 4 + COMMAND_BYTES), (DESCRIPTOR, 1024))
    pair = TransportPair(elf, app, windows, Controller)
    bind_workers(pair)
    pair.call("mailbox_init", 0x279C)
    launch_hci_task(pair, controller=True)
    pair.attach()
    for cpu in pair.both:
        # BR23 reserves 2560 bytes here. Only the first 512 belong to the queue.
        cpu.store(COMMAND_MEMORY + COMMAND_BYTES, COMMAND_TAIL)
        prepare_controller(cpu)
        require(cpu.load(COMMAND_MEMORY + COMMAND_BYTES, len(COMMAND_TAIL)) == COMMAND_TAIL,
                "HCI startup wrote past the command queue")
        require(cpu.read(0xE578, "I") == (cpu.symbols.get("controller_receive", 0x1E181D8),),
                "HCI callback registration")
        worker, = cpu.read(0xE5A0, "I")
        require(worker == cpu.symbols.get("hci_worker_name", 0x1E16475) and
                cpu.load(worker, 15) == b"hci_controller\0", "HCI worker name")
        require(cpu.read(0xE5A4, "I") == (cpu.symbols.get("controller_process", 0x1E182A2),),
                "HCI worker registration")
    pair.check("HCI queue startup")
    return pair


def compare_controller(elf, app):
    pair = start_controller(elf, app)
    rng = random.Random(0x1E181D8)
    pool, message = COMMAND_MEMORY, DESCRIPTOR
    for length in (0, 1, 3, 4, 5, 17, 32, 127, 226, 240, 254):
        packets = []
        for _ in range(20):
            packet = rng.randbytes(length)
            for cpu in pair.both:
                cpu.store(DATA, packet)
                cpu.write(0xE574, "B", 0)
                cpu.write(0xE594+21, "BB", 0, 3)
            pair.call("controller_receive", 0x1E181D8, 1, DATA, length)
            if not pair.factory.read(0xE574, "B")[0]:
                break
            require(pair.factory.read(0xE594+21, "BB") == (1, 0), "Ready HCI worker")
            packets.append(packet)
        require(0 < len(packets) < 20, "HCI queue capacity")
        for packet in packets:
            pair.call("task_wait", 0x2646, message, result=True)
            require(pair.factory.read(message, "I") == (255,), "Controller notification")
            item = pair.call("packet_pop", 0x1E0E8DE, pool, result=True)
            require(pair.factory.read(item, "H") == (length,), "HCI command length")
            require(pair.factory.load(item+2, length) == packet, "HCI command FIFO")
            pair.call("packet_release", 0x1E0E4FE, item)

    # The first disallowed command length must not consume any of the
    # pool or wake the worker. The preceding case accepted 254 bytes.
    from diff_classic_faults import deny_malloc, halt
    from kernel import RUNNING

    queue = pair.call("mailbox_find", 0x1552, pair.factory.read(RUNNING, "I")[0], result=True)
    require(queue and pair.factory.read(queue+56, "I") == (0,), "Drained controller mailbox")
    snapshot = pair.factory.load(pool, COMMAND_BYTES)
    for cpu in pair.both:
        cpu.store(DATA, bytes((1, 0xFC, 252)) + bytes(252))
        cpu.write(0xE574, "B", 0)
        cpu.write(0xE594+21, "BB", 0, 3)
    halt(pair, "controller_receive", 0x1E181D8, 1, DATA, 255)
    require(pair.factory.load(pool, COMMAND_BYTES) == snapshot and
            pair.factory.read(0xE574, "B") == (0,) and
            pair.factory.read(0xE594+21, "BB") == (0, 3), "Rejected HCI command")
    for cpu in pair.both:
        require(cpu.read(queue+56, "I") == (0,), "Worker notified for a rejected HCI command")
        require(cpu.load(pool + COMMAND_BYTES, len(COMMAND_TAIL)) == COMMAND_TAIL,
                "HCI traffic wrote past the command queue")
    counts, coverage = pair.results()

    # A readiness request needs an 80-byte semaphore. Fail its allocation
    # with a running controller and check that the mailbox stays empty.
    pair = start_controller(elf, app)
    queue = pair.call("mailbox_find", 0x1552, pair.factory.read(RUNNING, "I")[0], result=True)
    require(queue and pair.factory.read(queue+56, "I") == (0,), "Controller mailbox")
    deny_malloc(pair)
    halt(pair, "controller_wait_ready", 0x1E17E48)
    for cpu in pair.both:
        require(cpu.events == [80] and cpu.read(queue+56, "I") == (0,),
                "Readiness message without a semaphore")
    extra, visited = pair.results()
    counts.update(extra)
    coverage.update(visited)
    return counts, coverage


def compare_controller_mail(elf, app):
    from diff_tasks import boot

    pair = boot(elf, app)
    message, link, connection = 0x7200, 0x18000, 0x11424
    pair.windows += ((0x11394, 288),)
    pair.call("controller_post", 0x1E17EEA, 255, 0)  # Task absent.
    launch_hci_task(pair, controller=True)

    def consume(*words):
        pair.call("task_wait", 0x2646, message, result=True, budget=15000)
        require(pair.factory.read(message, f"{len(words)}I") == words, "Controller message contents")

    def post_link(*words):
        # The two register arguments are saved just before the first
        # incoming stack word. The cursor follows the event prefix and
        # becomes a payload slot only for the four-word case.
        for cpu in pair.both:
            cpu.store(cpu.call_stack-48, b"\xa5"*20)
        pair.call("controller_post_link", 0x1E17F6C, link, len(words), *words, result=True)
        for cpu in pair.both:
            frame = (link, *words)
            if len(words) < 4:
                cursor = cpu.call_stack - 8 + 4*len(words)
                frame += (0xA5A5A5A5,)*(3-len(words)) + (cursor,)
            require(cpu.read(cpu.call_stack-48, "5I") == frame, "Controller link argument slots")
        consume(0x400001, link, *words)

    for n in range(16):
        words = tuple(range(40, 40+n))
        pair.call("controller_post", 0x1E17EEA, 0x400002, n, *words, budget=15000)
        consume(0x400002, *words)
        if n < 4:
            post_link(*words)
    post_link(0x1234, 0x5678, 0x9ABC, 0xDEF0)
    for cpu in pair.both:
        cpu.write(connection+88, "H", 0x2A)
        cpu.write(connection+116, "I", link)
    absent = pair.call("controller_link_command", 0x1E18246, 0x2B, 2, 0x406, 0x13,
                       result=True)
    require(absent == (-22 & 0xFFFFFFFF), "Unknown command handle")
    for handle, expected in ((0, 1), (0x2B, 0)):
        result = pair.call("classic_disconnect", 0x1E20036, handle, 0x13, result=True)
        require(result == expected, "Only the zero handle fails synchronous lookup")
    pair.call("controller_link_command", 0x1E18246, 0x2A, 2, 0x406, 0x08, result=True)
    consume(0x400003, connection, 0x406, 0x08)
    for reason in (0x13, 0x16, 0xFF):
        pair.call("classic_disconnect", 0x1E20036, 0x2A, reason, result=True)
        consume(0x400003, connection, 0x406, reason)

    # The mailbox holds 512 bytes including the message headers.
    for _ in range(8):
        pair.call("controller_post", 0x1E17EEA, 0x400002, 15, *range(15), budget=15000)
    for active in (0, 1):
        for cpu in pair.both:
            cpu.cpu.set_reg("icfg", 0x300 | active)
        require(pair.call("controller_post_link", 0x1E17F6C, link, 0, result=True) == 21,
                "Controller may not wait on itself")
    pair.call("controller_post", 0x1E17EEA, 255, 0)  # Interrupt cannot wait.
    return pair.results()


def compare_mail_retry(elf, app):
    """Block a producer on a full controller mailbox and resume its real call frame."""
    from context import Contexts, TASK_ENTRY
    from diff_tasks import NAME
    from kernel import DEADLINE, LOCK_DEPTH, READY, SCHEDULER, STORAGE, TICKS, check_assert_halt

    pair = KernelPair(elf, app, ((SCHEDULER, 52), (READY, 268), (STORAGE, 64)), Contexts)
    entry, link, connection = TASK_ENTRY + 4, 0x18000, 0x11424
    for cpu in pair.both:
        cpu.prepare((0, 7), (5, 10))
        cpu.write(NAME, "12s", b"btctrler")
        cpu.write(connection + 88, "H", 0x2A)
        cpu.write(connection + 116, "I", link)
    pair.call("mailbox_init", 0x279C)
    pair.call("task_launch", 0x1E29986, entry, NAME)
    worker = pair.call("task_find", 0x14EA, NAME, result=True)
    queue = pair.call("mailbox_find", 0x1552, worker, result=True)
    producer = pair.factory.tasks[1]
    # Compare the complete TCBs, including both saved stack pointers,
    # and the mailbox header and all 512 bytes of its storage.
    pair.windows += ((worker, 92), (producer, 92), (queue, 80 + 512))
    attempts = {cpu: [] for cpu in pair.both}

    def observe(cpu, destination, kind, count, data):
        attempts[cpu].append((destination, kind, cpu.tops[producer]-data, cpu.read(data, f"{count}I")))

    for cpu in pair.both:
        cpu.observe_call(cpu.symbols.get("task_post", 0x259E), lambda *a, c=cpu: observe(c, *a))
        cpu.entries[entry] = worker
        cpu.cpu.add_breakpoint(entry)
        cpu.tops[worker] = cpu.read(worker + 64, "I")[0] + 4 * cpu.read(worker + 4, "I")[0]
        require(cpu.start() == producer, "Producer must start above the controller")
    pair.check("Controller ready")

    def run(expected, name, pc, *args, status=None):
        interrupts = []
        for cpu in pair.both:
            current = cpu.invoke(name, pc, *args) if pc else cpu.tick()
            require(current == expected, f"{name}: scheduled the wrong task")
            if status is not None:
                require(cpu.cpu.r[0] == status, f"{name}: unexpected return value")
            interrupts.append(cpu.cpu.get_reg("irq_entries"))
        require(interrupts[0] == interrupts[1], f"{name}: interrupt count")
        pair.check(name)

    def receive(*words):
        run(worker, "task_wait", 0x2646, STORAGE, status=13)
        require(pair.factory.read(STORAGE, f"{len(words)}I") == words, "Controller FIFO order")

    for name, pc, args, message, depth in (
            ("controller_post_link", 0x1E17F6C, (link, 2, 1, 0), (0x400001, link, 1, 0), 48),
            ("controller_post", 0x1E17EEA, (0x400002, 2, 7, 8), (0x400002, 7, 8), 88),
            ("controller_link_command", 0x1E18246, (0x2A, 2, 0x406, 0x13),
             (0x400003, connection, 0x406, 0x13), 56)):
        for i in range(8):
            for cpu in pair.both:
                cpu.write(STORAGE, "15I", i, *range(1, 15))
            run(producer, "task_post", 0x259E, NAME, 0x400002, 15, STORAGE, status=0)
        require(pair.factory.read(queue + 56, "I") == (128,), "Full controller mailbox")
        for cpu in pair.both:
            attempts[cpu].clear()
        now, = pair.factory.read(TICKS, "I")
        run(worker, name, pc, *args)
        require(pair.factory.read(DEADLINE, "I") == (now + 2,), "First controller retry")
        if name == "controller_link_command":
            # The sender resolved the handle before it blocked. Changing the
            # live connection must not trigger a second lookup on resumption.
            for cpu in pair.both:
                cpu.write(connection + 88, "H", 0)
        # Keep the mailbox full through the first retry. Freeing one record
        # then permits delivery only at the second two-tick deadline.
        run(worker, "Blocked producer", None)
        run(worker, "Retry while full", None)
        require(pair.factory.read(DEADLINE, "I") == (now + 4,), "Second controller retry")
        receive(0x400002, 0, *range(1, 15))
        run(worker, "Space available", None)
        run(producer, "Retry succeeds", None, status=None if name == "controller_post" else 0)
        for cpu in pair.both:
            destination = cpu.symbols.get("controller_name", 0x1E1645E)
            require(attempts[cpu] == [(destination, message[0], depth, message[1:])]*3,
                    f"{name} must retry the same stack message twice")
        require(pair.factory.read(queue + 56, "I") == (112 + len(message),), "Queued retry")
        run(worker, "task_delay", 0x1908, 1)
        for i in range(1, 8):
            receive(0x400002, i, *range(1, 15))
        receive(*message)
        require(pair.factory.read(queue + 56, "I") == (0,), "Duplicate controller delivery")
        run(producer, "Resume producer", None)

    # The ordinary command API rejects both 16 words and a negative count
    # before reading any arguments or publishing a queue entry.
    for count in (16, 0xFFFFFFFF):
        for cpu in pair.both:
            core = cpu.cpu
            cpu.write(LOCK_DEPTH, "I", 0)
            core.set_reg("icfg", 0x300)
            assertion = cpu.symbols.get("cpu_assert_debug", 0x1E003AC)
            core.add_breakpoint(assertion)
            core.pc = cpu.symbols.get("controller_post", 0x1E17EEA)
            core.set_reg("sp", cpu.tops[producer])
            core.set_reg(0, 0x400002)
            core.set_reg(1, count)
            cpu.resume(core.pc, 64, (assertion,))
            require(core.pc == assertion, "Controller message argument limit")
            check_assert_halt(cpu)
            require(cpu.read(queue + 56, "I") == (0,), "No rejected controller message")
        pair.check("Controller message limit")
    return pair.results()


def compare_dispatch(elf, app):
    from diff_le import LAYER
    from machine import OK, RETURN

    pair = start_controller(elf, app)
    info, host, pool, worker = 0x4D58, 0x18600, 0x18700, 0xE594
    pair.windows += ((info, 160), (host, 0x500), (0x6EC4, 18), (0x11394, 288))
    pair.call("buffer_init", 0x1E2AFD6, pool, 1024, result=True)
    for cpu in pair.both:
        cpu.write(CONTROLLER+508, "I", host)
        cpu.write(host, "III", pool, pool, 1)
        cpu.store(info+129, bytes(range(16)))

    def submit(opcode, fields=b""):
        command = opcode.to_bytes(2, "little") + bytes([len(fields)]) + fields
        for cpu in pair.both:
            cpu.store(DATA, command)
        pair.call("controller_receive", 0x1E181D8, 1, DATA, len(command))
        pair.call("task_wait", 0x2646, DESCRIPTOR, result=True)

    def process(expected, more=False):
        pair.call("workers_run", 0x1E0EE76, 0x4D40, budget=20000)
        require(pair.factory.read(worker+21, "BB") == (int(more), 0), "Worker readiness")
        require(pair.factory.read(0xE574, "B") == (int(more),), "Controller pending")
        event = pair.call("buffer_pop", 0x1E2B12A, pool, result=True)
        if expected is not None:
            require(event and pair.factory.load(event, len(expected)+1) == bytes([len(expected)])+expected,
                    f"Controller event {expected.hex()}")
            pair.call("buffer_release", 0x1E2AD56, event)
        else:
            require(not event, "Unexpected controller event")

    def complete(opcode, result):
        return bytes([14, 3+len(result), 1])+opcode.to_bytes(2, "little")+result

    process(None)
    mask = bytes.fromhex("ff ff ff ff ef ff ff 3f")
    submit(0x0C01, mask)
    submit(0x1001)
    process(complete(0x0C01, b"\0"), more=True)
    require(pair.factory.load(info, 8) == mask, "Event mask")
    process(complete(0x1001, bytes.fromhex("00 0a 2031 0a d605 bb22")))
    for opcode, result in ((0x1002, b"\0"+pair.factory.load(info+18, 64)),
                           (0x1003, b"\0"+pair.factory.load(info+121, 8)),
                           (0x1005, bytes.fromhex("00 8002 40 0a00 0800")),
                           (0x1009, b"\0"+pair.factory.load(info+115, 6)),
                           (0x100A, b"\1"), (0x13FF, b"\1"), (0xFC09, b"\1")):
        submit(opcode)
        process(complete(opcode, result))
    for page in range(3):
        submit(0x1004, bytes([page]))
        process(complete(0x1004, bytes([0, page, 2])+pair.factory.load(info+121+8*page, 8)))
    for opcode in range(0x1800, 0x180B):
        submit(opcode)
        if opcode in (0x1801, 0x1802, 0x1803, 0x1807, 0x1808, 0x1809):
            process(None)
        else:
            process(complete(opcode, bytes([int(opcode != 0x1804)])))
    for opcode, status in ((0x0406, 2), (0x041D, 0)):
        submit(opcode, b"\x2a\xf0\x13")
        process(bytes([15, 4, status, 1])+opcode.to_bytes(2, "little"))
    for opcode in range(0x1400, 0x140A):
        submit(opcode, b"\x2a\xf0")
        if opcode in (0x1406, 0x1408):
            process(None)
        else:
            result = {0x1403: b"\x00\x2a\x00\x64", 0x1405: b"\x00\x2a\x00\x00"}.get(opcode, b"\1")
            process(complete(opcode, result))

    # Both status replies use the low twelve handle bits. No active
    # connection is required to report the fixed quality and RSSI values.
    for handle in (0, 0x0EFF):
        encoded = handle.to_bytes(2, "little")
        for opcode, value in ((0x1403, 100), (0x1405, 0)):
            submit(opcode, encoded)
            process(complete(opcode, b"\0"+encoded+bytes([value])))

    for opcode, args, reply in ((0x2001, mask, b"\0"), (0x2004, b"", b"\1"),
                                (0x200F, b"", b"\x00\x19"), (0x2010, b"", b"\0"),
                                (0x2012, b"\1ABCDEF", b"\x12"),
                                (0x202F, b"", bytes.fromhex("00 fb00 4808 fb00 4808"))):
        submit(opcode, args)
        process(complete(opcode, reply))

    # The shared disconnect and version commands select the LE handler
    # by the low twelve bits. The handler checks the entire host word.
    # A tagged handle therefore selects a link but fails the second lookup.
    link = 0x18C00
    pair.windows += ((LAYER+32, 12), (link, 304))
    for cpu in pair.both:
        cpu.write(LAYER+32, "HB", 1, 1)
        cpu.write(LAYER+36, "II", link+44, link+44)
        cpu.store(link, bytes(304))
        cpu.write(link+44, "II", LAYER+36, LAYER+36)
        cpu.write(link+52, "B", 7)
        cpu.write(link+112, "H", 0x50)
    for opcode in (0x0406, 0x041D, 0x2016):
        submit(opcode, b"\x50\xf0" + (b"\x13" if opcode == 0x0406 else b""))
        process(bytes((15, 4, 2, 1)) + opcode.to_bytes(2, "little"))
    submit(0x2022, bytes.fromhex("50 f0 50 00 e8 03"))
    process(complete(0x2022, bytes.fromhex("02 50 00")))
    require(pair.factory.read(link+52, "B") == (7,), "Tagged commands must not close the link")

    for selector, item in ((0, 0), (0x19, 0), (0x1A, 0), (0x59, 0), (3, 0x8C),
                           (3, 0x28C), (3, 0x25C), (3, 0x5C), (3, 0)):
        # The controller accepts at most 254 bytes including the command
        # header. Check that Harmony preserves the entire unused tail.
        request = bytearray(range(251 if item == 0x25C else 32))
        request[1] = 0
        request[7] = selector
        request[11:13] = item.to_bytes(2, "little")
        submit(0xFC00, request)
        request[1] = 1
        if selector == 0x19:
            request[11:13] = b"\xbb\x22"
        elif selector == 0x1A:
            request[11] = 7
        elif selector == 0x59:
            request[9] = 1
        elif item == 0x28C:
            request[17] = 1
        elif item == 0x25C:
            request[13:25] = pair.factory.load(0x1E17B06, 12)
        process(bytes([255, len(request)])+request)

    for cpu in pair.both:
        cpu.write(0x11424+88, "H", 0x2A)
    submit(0x0406, b"\x2a\xf0\x13")
    process(bytes.fromhex("0f 04 00 01 06 04"))
    pair.call("task_wait", 0x2646, DESCRIPTOR, result=True)
    require(pair.factory.read(DESCRIPTOR, "4I") == (0x400003, 0x11424, 0x0406, 0x13),
            "Link command after successful disconnect")

    # This controller build ignores the length inside the LE command
    # handler, but its caller still forwards the complete HCI header.
    for cpu in pair.both:
        cpu.commands = []

        def le_command(opcode, parameters, length, *_, machine=cpu):
            machine.commands.append((opcode, length, machine.load(parameters, length)))
            return 1

        cpu.hook(cpu.symbols.get("le_command", 0x1E1C6F4), le_command)
    for length in (0, 1, 37, 251):
        payload = bytes(range(length))
        submit(0x2034, payload)
        process(None)
        for cpu in pair.both:
            require(cpu.commands.pop() == (0x2034, length, payload), "LE controller call ABI")

    # An unsupported command in a known group gets a completion above.
    # An unrecognised group stops the worker in the fatal handler.
    submit(0x1C01)
    for cpu in pair.both:
        core = cpu.cpu
        assertion = cpu.symbols.get("cpu_assert_debug", 0x1E003AC)
        core.add_breakpoint(assertion)
        core.pc = cpu.symbols.get("workers_run", 0x1E0EE76)
        core.set_reg("sp", cpu.call_stack)
        core.set_reg("rets", RETURN)
        core.set_reg(0, GROUP)
        require(cpu.resume(core.pc, 20000, (assertion,)) == assertion, "Unknown HCI group")
        core.del_breakpoint(assertion)
        require(cpu.run(128) == 128 and core.status == OK, "Fatal HCI assertion")
        spin = core.pc
        require(core.step() == 1 and core.pc == spin, "Controller halted")
    pair.check("Unsupported HCI command group")
    return pair.results()


if __name__ == "__main__":
    import sys
    from machine import reference

    image, factory = sys.argv[1], reference(sys.argv[2])
    commands, sent = compare(image, factory)
    transport, received = compare_transport(image, factory)
    controller, queued = compare_controller(image, factory)
    calls = sum(commands.values()) + sum(transport.values()) + sum(controller.values())
    print(f"HCI and H4 transport {calls} calls, {len(sent | received | queued)} instruction bytes visited")
