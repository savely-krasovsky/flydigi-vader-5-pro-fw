"""Controller commands, detach reports and release of link manager resources."""

from diff_acl_receive import enqueue
from diff_discovery import DATA, INFO, PEER, READY, DiscoveryPort, event, intervals, setup
from diff_exchange import ALLOCATED, EXCHANGE
from diff_link_control import ROLE
from diff_radio import CONFIG
from diff_radio_link import open_link
from diff_sniff import FIRST, LINKS, SNIFF, pop
from diff_voice import open_voice
from machine import require
from timers import HANDLER

PENDING = FIRST+32
IDLE = bytes.fromhex("fe 02 0000")


class DecoderPort(DiscoveryPort):
    # Check both the PDU and the controller state across callbacks which
    # can replace a link or recycle a packet while handling a request.
    ordered_windows = (*DiscoveryPort.ordered_windows, (CONFIG, 0x4F74-CONFIG),
                       (EXCHANGE, 5128), (0xA95C, 15360), (FIRST, 288),
                       (DATA, LINKS+640-DATA))


def connected(elf, app, port=DiscoveryPort, *, reserved_frames=0):
    pair = setup(elf, app, port)
    pair.windows += ((SNIFF-4, 12), (DATA, 128))
    for _ in range(reserved_frames):
        require(pair.call("radio_frame_alloc", 0x1E21888, result=True), "Reserve radio frame")
    link = open_link(pair, 0, 0)
    for cpu in pair.both:
        cpu.write(FIRST+88, "H", 8)
        cpu.write(FIRST+116, "I", link)
        cpu.write(PENDING, "II", PENDING, PENDING)
        cpu.hook(cpu.symbols.get("task_delay", 0x1908),
                 lambda ticks, *_, m=cpu: m.events.append(("delay", ticks)))
    return pair, link


def delays(pair, *ticks):
    for cpu in pair.both:
        values = [e[1] for e in cpu.events if e[0] == "delay"]
        require(values == list(ticks), f"Detach delays {values}")


def compare(elf, app):
    pair, link = connected(elf, app, DecoderPort)

    def command(opcode, *options):
        for cpu in pair.both:
            cpu.write(DATA, "II", FIRST, opcode)
            cpu.write(DATA+8, "5I", *options, *([0]*(5-len(options))))
        pair.call("lmp_connection_command", 0x1E1FEF2, DATA, budget=50000)

    command(0x456)
    # The controller forwards the request in place. Only the active
    # command fields are part of the producer's message.
    for cpu in pair.both:
        cpu.write(FIRST+140, "I", ROLE)

        def receive(connection, packet, request, _, machine=cpu):
            machine.events.append(("request", connection, packet, request))
            return 0

        cpu.hook(ROLE, receive)
    command(0x80b, 0)
    for cpu in pair.both:
        require(("request", FIRST, 0, DATA+4) in cpu.events, "Borrow command from the mailbox")
        cpu.write(FIRST+140, "I", 0)
    require(pair.factory.read(FIRST+43, "B") == (0,), "No role change")
    command(0x80b, 1)
    require(pair.factory.read(FIRST+43, "B") == (1,), "New role")
    command(0xc35)
    command(0xcfc, 0x1234)
    require(pop(pair, link) == bytes.fromhex("fc 67 34"), "Vendor request")
    command(0x803, 80, 32, 2, 1)
    require(event(pair) == bytes.fromhex("14 06 0c 0800 00 0000"), "Sniff disallowed")
    command(0x804)
    require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Exit sniff")
    pair.call("lmp_authentication_complete", 0x1E1CD6A, 8, 5)
    require(event(pair) == bytes.fromhex("06 03 05 0800"), "Authentication report")
    pair.call("lmp_connection_complete", 0x1E1CF52, link, 0, 8, 1)
    delays(pair, 1)
    require(event(pair) == bytes.fromhex("03 0b 00 0800") + PEER + b"\1\0", "Connected")
    for cpu in pair.both:
        cpu.write(FIRST+80, "I", 2)
    command(0x406, 0x13)
    delays(pair, 20, 2, 40)
    require(event(pair) == bytes.fromhex("05 04 00 0800 13"), "Disconnected")
    require(event(pair) == IDLE, "Release notification")
    require(pair.factory.read(ALLOCATED, "B") == (0,), "Radio frame released")
    return pair.results()


def compare_pending(elf, app):
    pair, link = connected(elf, app, DecoderPort)
    open_voice(pair, 2, 7, 12, link=link)
    timeout = pair.call("timer_once", 0x1E2A626, FIRST, HANDLER, 1000, result=True)
    require(timeout and intervals(pair) == [1000], "One pending timeout")
    for cpu in pair.both:
        cpu.write(FIRST+12, "H", timeout)
    for _ in range(2):
        pair.call("lmp_role_open", 0x1E1CF7E, FIRST)
    change, = pair.factory.read(FIRST+132, "I")
    timers = [pair.call("slot_timer_allocate", 0x1E21C0A, result=True) for _ in range(2)]
    pair.call("sniff_open", 0x1E2741A, FIRST, result=True)
    name, esco, cipher, pairing, workspace = [
        pair.call("lmp_malloc", 0x1E1CD82, n, result=True) for n in (32, 28, 72, 208, 36)]
    # Keep host credits outstanding on both sides of a consecutive run
    # of discardable packets, including a released packet at the tail.
    held, audio, rejected, second, tail = [
        enqueue(pair, 2, b"\0\0\1\0", queue=PENDING) for _ in range(5)]
    for cpu in pair.both:
        cpu.write(change+12, "BB", *timers)
        cpu.write(FIRST+1, "B", 0x16)
        cpu.write(FIRST+6, "B", 1)
        cpu.write(FIRST+20, "II", name, READY)
        cpu.write(FIRST+75, "B", 2)
        cpu.write(FIRST+80, "I", 9)
        cpu.write(FIRST+124, "II", esco, cipher)
        cpu.write(FIRST+136, "I", pairing)
        cpu.write(pairing+204, "I", workspace)
        cpu.write(esco, "BBB", 32, 0, 2)
        cpu.write(audio+14, "B", 1)
        cpu.write(rejected+11, "B", 1)
        cpu.write(tail+14, "B", 1)
    pair.call("lmp_release_connections", 0x1E1F41A, budget=100000)
    delays(pair, 2)
    require(pair.factory.read(PENDING, "II") == (held, second), "Still waiting for host")
    require(pair.factory.read(held, "II") == (second, PENDING), "Retain host queue order")
    require(pair.factory.read(second, "II") == (PENDING, held), "Repair the tail link")
    require(pair.factory.read(FIRST+120, "5I") == (0,)*5, "Services released")
    require(pair.factory.read(link+256, "I") == (0,), "Synchronous radio link closed")
    require(not intervals(pair) and pair.factory.read(FIRST+12, "H") == (0,),
            "Outstanding one-shot timer cancelled")
    require(event(pair) == bytes.fromhex("05 0b 00 2000 16 02") + PEER, "Voice released")
    require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Sniff released")
    # Each host completion can arrive on a separate pass. Only the
    # final completion may report the detach and release the link.
    for cpu in pair.both:
        cpu.write(held+11, "B", 1)
    pair.call("lmp_release_connections", 0x1E1F41A, budget=100000)
    delays(pair, 2)
    require(pair.factory.read(PENDING, "II") == (second, second), "Last host credit retained")
    require(pair.factory.read(second, "II") == (PENDING, PENDING), "Single pending host packet")
    require(event(pair) is None, "No duplicate service reports")

    for cpu in pair.both:
        cpu.write(second+11, "B", 1)
    pair.call("lmp_release_connections", 0x1E1F41A, budget=100000)
    delays(pair, 1, 40)
    require(event(pair) == bytes.fromhex("03 0b 16 0000") + PEER + b"\1\0", "Connection failed")
    require(event(pair) == IDLE, "Returned to idle")
    counts, coverage = pair.results()
    extra, visited = disconnect_audio(elf, app)
    counts.update(extra)
    coverage.update(visited)
    return counts, coverage


def disconnect_audio(elf, app):
    # Let receive and detach publish the ownership flags themselves.
    # The second audio packet is still in the radio queue at disconnect.
    pair, link = connected(elf, app, DecoderPort)
    rx_pool, used = 0xB55C, 0x114C6
    initial = pair.call("buffer_largest", 0x1E2AF84, rx_pool, result=True)
    for cpu in pair.both:
        cpu.write(FIRST+6, "B", 1)
        cpu.write(FIRST+14, "H", 0x41)
        cpu.write(FIRST+24, "I", READY)
        cpu.write(FIRST+80, "I", 2)
        cpu.write(DATA, "III", FIRST, 0x406, 0x13)
    packet = enqueue(pair, 2, bytes.fromhex("03 00 41 00") + b"abc", queue=link+232)
    require(pair.factory.read(packet+12, "BBB") == (0, 0, 0), "Initial packet ownership")
    pair.call("lmp_receive", 0x1E1F1F6, FIRST, budget=50000)
    require(pair.factory.read(packet+12, "BBB") == (1, 1, 1) and
            pair.factory.read(PENDING, "II") == (packet, packet), "Pending audio packet")
    enqueue(pair, 2, bytes.fromhex("02 00 41 00") + b"de", queue=link+232)
    require(pair.call("lmp_audio_queued", 0x1E1F840, FIRST, result=True) == 5,
            "Pending and unread audio payload")
    pair.call("lmp_connection_command", 0x1E1FEF2, DATA, budget=100000)
    delays(pair, 20, 2, 40)
    require(pair.factory.read(READY+56, "I") == (3,), "Two audio packets and detach wakeup")
    require(pair.factory.read(PENDING, "II") == (PENDING, PENDING) and
            pair.factory.read(ALLOCATED, "B") == (0,), "Pending queue and frame released")
    require(pair.call("buffer_largest", 0x1E2AF84, rx_pool, result=True) == initial and
            pair.factory.read(used, "h") == (0,), "Restored RX pool and quota")
    require(event(pair) == bytes.fromhex("05 04 00 0800 13") and event(pair) == IDLE,
            "Audio disconnect notifications")
    return pair.results()


def compare_timeout(elf, app):
    pair, _ = connected(elf, app, DecoderPort)
    for required, enabled in ((0, 0), (1, 4), (1, 0)):
        for cpu in pair.both:
            cpu.write(FIRST+80, "I", 2)
            cpu.write(FIRST+78, "B", enabled)
            cpu.write(INFO+146, "B", required << 6)
        pair.call("lmp_connection_timeout", 0x1E1F5C8, FIRST, budget=100000)
        if required and not enabled:
            delays(pair, 20, 2, 40)
            require(event(pair) == bytes.fromhex("05 04 00 0800 08"), "Connection timed out")
            require(event(pair) == IDLE, "Timeout released radio")
        else:
            delays(pair)
            require(event(pair) is None, "No timeout")
    return pair.results()
