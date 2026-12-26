"""HCI reset with pending scans, page completion and shared radio resources."""

from board import CONTROLLER
from diff_activity import IDLE_WINDOWS, TIMER, CURRENT, bind, define
from diff_classic_start import STATE, start
from diff_exchange import ALLOCATED
from machine import require
from timers import NORMAL, READY, TIMER_RAM, USER, timers

DATA, DESCRIPTOR = 0x18300, 0x18400
INFO, REQUEST, PENDING, CONNECTIONS = 0x4D58, 0x4ED0, 0x114B4, 0x11394
HOST, POOL = 0x18600, 0x18700
PEER = bytes.fromhex("123456789abc")
PAGE, PAGE_SCAN, INQUIRY_SCAN = 0x4F5C, 0x4F60, 0x4F68


def setup(elf, app):
    pair = start(elf, app)
    pair.windows += (*IDLE_WINDOWS, *TIMER_RAM, (INFO, 160), (REQUEST, 16), (PENDING, 16),
                     (HOST, 1280), (READY, 80), (CONTROLLER+508, 4))
    pair.call("buffer_init", 0x1E2AFD6, POOL, 1024, result=True)
    pair.call("semaphore_create", 0x2424, READY, 0)
    for cpu in pair.both:
        cpu.write(CONTROLLER+508, "I", HOST)
        cpu.write(HOST, "III", POOL, POOL, 1)
        cpu.store(DATA, PEER)
        bind(cpu)
    return pair


def command(pair, opcode, data=b""):
    packet = opcode.to_bytes(2, "little") + bytes([len(data)]) + data
    for cpu in pair.both:
        cpu.store(DATA+32, packet)
    pair.call("controller_receive", 0x1E181D8, 1, DATA+32, len(packet))
    pair.call("task_wait", 0x2646, DESCRIPTOR, result=True)
    pair.call("workers_run", 0x1E0EE76, 0x4D40, budget=100000)


def event(pair):
    item = pair.call("buffer_pop", 0x1E2B12A, POOL, result=True)
    if not item:
        return None
    size, = pair.factory.read(item, "B")
    result = pair.factory.load(item+1, size)
    pair.call("buffer_release", 0x1E2AD56, item)
    return result


def intervals(pair):
    # A cancellation remains linked until the timer task runs.
    entries = (pair.factory.read(timer+24, "I")[0] for timer in timers(pair.factory, NORMAL))
    return sorted(word & 0xffffff for word in entries if not word & (1 << 24))


def compare(elf, app):
    pair = setup(elf, app)
    for mask in (1, 2, 3, 3, 7, 4, 0, 255, 0):
        pair.call("lmp_scan_enable", 0x1E1F398, mask, budget=50000)
        require(intervals(pair) == [d for bit, d in ((1, 10), (2, 300)) if bit & mask],
                "Scan delays")
    for name in (0, 1):
        pair.call("lmp_page", 0x1E1FDEC, name, DATA, 2, 0x8421)
        require(pair.call("lmp_name_pending", 0x1E1F6AC, result=True) == name, "Name request")
        require(intervals(pair) == [20], "Page delay")
        pair.call("lmp_cancel_page", 0x1E1FDC4, budget=50000)
        expected = bytes.fromhex("03 0b fd 0000") + PEER + b"\x01\0"
        require(event(pair) == (None if name else expected), "Cancelled page")
        for reason in (-22, -35, 0):
            for cpu in pair.both:
                cpu.write(REQUEST+6, "B", name)
            pair.call("lmp_page_complete", 0x1E1F634, DATA, reason, budget=50000)
            reply = event(pair)
            if name:
                expected = b"\x07\x07\x04" + PEER if reason == -35 else None
            elif reason:
                status = 4 if reason == -35 else 253
                expected = bytes([3, 11, status, 0, 0]) + PEER + b"\x01\0"
            else:
                expected = None
            require(reply == expected, f"Page completion {name} {reason}: {reply}")
    for cpu in pair.both:
        cpu.write(CONNECTIONS+80, "I", 8)
    for name, pc in (("begin_page", 0x1E1F606), ("begin_inquiry_scan", 0x1E1F0B4),
                     ("begin_page_scan", 0x1E1F08C)):
        pair.call(name, pc, 0)
    require(intervals(pair) == [50]*3, "Retry on pending detach")
    pair.call("classic_reset", 0x1E20624, budget=100000)
    require(not intervals(pair), "Reset cancels retries")
    return pair.results()


def compare_reset(elf, app):
    pair = setup(elf, app)
    for kind, ptr, size, activity, frame_offset in ((16, PAGE, 116, 52, 108),
                                                  (2, INQUIRY_SCAN, 304, 272, 300),
                                                  (4, PAGE_SCAN, 124, 64, 120)):
        item = pair.call("bt_malloc", 0x1E1C952, size, result=True)
        frame = pair.call("radio_frame_alloc", 0x1E21888, result=True)
        require(item and frame, "Discovery resources")
        for cpu in pair.both:
            cpu.write(ptr, "I", item)
            cpu.write(item+frame_offset, "I", frame)
            define(cpu, item+activity, 1, kind)
            if kind == 16:
                cpu.write(item+1, "B", 3)
                cpu.store(item+84, PEER)
                cpu.write(item+112, "I", 0x1E1F634)
        pair.call("activity_add", 0x1E04E50, item+activity)
    pair.call("timer_user_start", 0x1E2A96A)
    timer, = timers(pair.factory, USER)
    timer_id, = pair.factory.read(timer+28, "H")
    for cpu in pair.both:
        cpu.write(STATE+98, "BBH", 8, 45, timer_id)
    command(pair, 0x0c03)
    require(event(pair) == bytes.fromhex("03 0b fd 0000") + PEER + b"\x01\0", "Page event")
    require(event(pair) == bytes.fromhex("0e 04 01 03 0c 00"), "HCI Reset complete")
    require(not event(pair), "No extra HCI events")
    require(pair.factory.read(ALLOCATED, "B") == (0,), "All frames released")
    require(pair.factory.read(TIMER, "B") == (255,), "Rotation stopped")
    require(pair.factory.read(CURRENT, "I") == (0,), "Activities stopped")
    pair.call("timer_high_dispatch", 0x1E2A780)
    require(not list(timers(pair.factory, USER)), "Supervision stopped")
    command(pair, 0x0c03)
    require(event(pair) == bytes.fromhex("0e 04 01 03 0c 00"), "Repeated HCI Reset")
    return pair.results()
