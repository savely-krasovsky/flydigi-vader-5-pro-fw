"""Controller commands, detach reports and release of link manager resources."""

from addresses import at, field, size
from machine import require
from test_diff_acl_receive import enqueue
from test_diff_discovery import DATA, PEER, READY, DiscoveryPort, event, intervals, setup
from test_diff_exchange import ALLOCATED, EXCHANGE
from test_diff_link_control import ROLE
from test_diff_radio_link import open_link
from test_diff_sniff import FIRST, LINKS, SNIFF, classic, pop
from test_diff_voice import open_voice
from timers import HANDLER

PENDING = classic("pending_acl")
IDLE = bytes.fromhex("fe 02 0000")

# The variables of both controllers follow each other. The core has too few
# memory regions to watch each of them on its own.
STATE = at("radio_config"), at("msbc_sequence") + 4 - at("radio_config")


class DecoderPort(DiscoveryPort):
    # Check both the PDU and the controller state across callbacks which
    # can replace a link or recycle a packet while handling a request.
    ordered_windows = (*DiscoveryPort.ordered_windows, STATE,
                       (EXCHANGE, size("ClassicExchange")),
                       (at("acl_tx_pool"), size("acl_tx_pool")),
                       (at("acl_rx_pool"), size("acl_rx_pool")), (FIRST, size("connections")),
                       (DATA, LINKS+640-DATA))


def connected(elf, app, port=DiscoveryPort, *, reserved_frames=0):
    pair = setup(elf, app, port)
    pair.windows += ((at("active_sniff_links"), 1), (SNIFF, 4), (at("secondary_sniff"), 4),
                     (DATA, 128))
    for _ in range(reserved_frames):
        require(pair.call("radio_frame_alloc", result=True), "Reserve radio frame")
    link = open_link(pair, 0, 0)
    for cpu in pair.both:
        cpu.write(classic("handle"), "H", 8)
        cpu.write(classic("link"), "I", link)
        cpu.write(PENDING, "II", PENDING, PENDING)
        cpu.hook(cpu.symbols["task_delay"],
                 lambda ticks, *_, m=cpu: m.events.append(("delay", ticks)))
    return pair, link


def delays(pair, *ticks):
    for cpu in pair.both:
        values = [e[1] for e in cpu.events if e[0] == "delay"]
        require(values == list(ticks), f"Detach delays {values}")


def test_lmp_release(elf, app):
    pair, link = connected(elf, app, DecoderPort)

    def command(opcode, *options):
        for cpu in pair.both:
            cpu.write(DATA, "II", FIRST, opcode)
            cpu.write(DATA+8, "5I", *options, *([0]*(5-len(options))))
        pair.call("lmp_connection_command", DATA, budget=50000)

    command(0x456)
    # The controller forwards the request in place. Only the active
    # command fields are part of the producer's message.
    for cpu in pair.both:
        cpu.write(classic("role_handler"), "I", ROLE)

        def receive(connection, packet, request, _, machine=cpu):
            machine.events.append(("request", connection, packet, request))
            return 0

        cpu.hook(ROLE, receive)
    command(0x80b, 0)
    for cpu in pair.both:
        require(("request", FIRST, 0, DATA+4) in cpu.events, "Borrow command from the mailbox")
        cpu.write(classic("role_handler"), "I", 0)
    require(pair.factory.read(classic("switch_role"), "B") == (0,), "No role change")
    command(0x80b, 1)
    require(pair.factory.read(classic("switch_role"), "B") == (1,), "New role")
    command(0xc35)
    command(0xcfc, 0x1234)
    require(pop(pair, link) == bytes.fromhex("fc 67 34"), "Vendor request")
    command(0x803, 80, 32, 2, 1)
    require(event(pair) == bytes.fromhex("14 06 0c 0800 00 0000"), "Sniff disallowed")
    command(0x804)
    require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Exit sniff")
    pair.call("lmp_authentication_complete", 8, 5)
    require(event(pair) == bytes.fromhex("06 03 05 0800"), "Authentication report")
    pair.call("lmp_connection_complete", link, 0, 8, 1)
    delays(pair, 1)
    require(event(pair) == bytes.fromhex("03 0b 00 0800") + PEER + b"\1\0", "Connected")
    for cpu in pair.both:
        cpu.write(classic("state"), "I", 2)
    command(0x406, 0x13)
    delays(pair, 20, 2, 40)
    require(event(pair) == bytes.fromhex("05 04 00 0800 13"), "Disconnected")
    require(event(pair) == IDLE, "Release notification")
    require(pair.factory.read(ALLOCATED, "B") == (0,), "Radio frame released")
    return pair.results()


def test_pending(elf, app):
    pair, link = connected(elf, app, DecoderPort)
    open_voice(pair, 2, 7, 12, link=link)
    timeout = pair.call("timer_once", FIRST, HANDLER, 1000, result=True)
    require(timeout and intervals(pair) == [1000], "One pending timeout")
    for cpu in pair.both:
        cpu.write(classic("encryption_timer"), "H", timeout)
    for _ in range(2):
        pair.call("lmp_role_open", FIRST)
    change, = pair.factory.read(classic("role_switch"), "I")
    timers = [pair.call("slot_timer_allocate", result=True) for _ in range(2)]
    pair.call("sniff_open", FIRST, result=True)
    name, esco, cipher, pairing, workspace = [
        pair.call("lmp_malloc", n, result=True) for n in (
            size("SniffConnection"), size("EscoConnection"), 72, size("PairingState"),
            size("TestMode"))]
    # Keep host credits outstanding on both sides of a consecutive run
    # of discardable packets, including a released packet at the tail.
    held, audio, rejected, second, tail = [
        enqueue(pair, 2, b"\0\0\1\0", queue=PENDING) for _ in range(5)]
    for cpu in pair.both:
        cpu.write(change + field("RoleSwitch.timer"), "BB", *timers)
        cpu.write(classic("error"), "B", 0x16)
        cpu.write(classic("audio_open"), "B", 1)
        cpu.write(classic("remote_name"), "II", name, READY)
        cpu.write(classic("mode"), "B", 2)
        cpu.write(classic("state"), "I", 9)
        cpu.write(classic("esco"), "II", esco, cipher)
        cpu.write(classic("pairing"), "I", pairing)
        cpu.write(pairing + field("PairingState.workspace"), "I", workspace)
        cpu.write(esco, "BBB", 32, 0, 2)
        cpu.write(audio + field("ReceivePacket.audio"), "B", 1)
        cpu.write(rejected + field("ReceivePacket.discard"), "B", 1)
        cpu.write(tail + field("ReceivePacket.audio"), "B", 1)
    pair.call("lmp_release_connections", budget=100000)
    delays(pair, 2)
    require(pair.factory.read(PENDING, "II") == (held, second), "Still waiting for host")
    require(pair.factory.read(held, "II") == (second, PENDING), "Retain host queue order")
    require(pair.factory.read(second, "II") == (PENDING, held), "Repair the tail link")
    require(pair.factory.read(classic("sniff"), "5I") == (0,)*5, "Services released")
    require(pair.factory.read(link + field("RadioLink.esco"), "I") == (0,),
            "Synchronous radio link closed")
    require(not intervals(pair) and pair.factory.read(classic("encryption_timer"), "H") == (0,),
            "Outstanding one-shot timer cancelled")
    require(event(pair) == bytes.fromhex("05 0b 00 2000 16 02") + PEER, "Voice released")
    require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Sniff released")
    # Each host completion can arrive on a separate pass. Only the
    # final completion may report the detach and release the link.
    for cpu in pair.both:
        cpu.write(held + field("ReceivePacket.discard"), "B", 1)
    pair.call("lmp_release_connections", budget=100000)
    delays(pair, 2)
    require(pair.factory.read(PENDING, "II") == (second, second), "Last host credit retained")
    require(pair.factory.read(second, "II") == (PENDING, PENDING), "Single pending host packet")
    require(event(pair) is None, "No duplicate service reports")

    for cpu in pair.both:
        cpu.write(second + field("ReceivePacket.discard"), "B", 1)
    pair.call("lmp_release_connections", budget=100000)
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
    rx_pool, used = at("acl_rx_pool"), at("acl_rx_quotas", "[0].used")
    initial = pair.call("buffer_largest", rx_pool, result=True)
    for cpu in pair.both:
        cpu.write(classic("audio_open"), "B", 1)
        cpu.write(classic("audio_channel"), "H", 0x41)
        cpu.write(classic("audio_ready"), "I", READY)
        cpu.write(classic("state"), "I", 2)
        cpu.write(DATA, "III", FIRST, 0x406, 0x13)
    packet = enqueue(pair, 2, bytes.fromhex("03 00 41 00") + b"abc",
                     queue=link + field("RadioLink.received"))
    require(pair.factory.read(packet + field("ReceivePacket.hold"), "BBB") == (0, 0, 0),
            "Initial packet ownership")
    pair.call("lmp_receive", FIRST, budget=50000)
    require(pair.factory.read(packet + field("ReceivePacket.hold"), "BBB") == (1, 1, 1) and
            pair.factory.read(PENDING, "II") == (packet, packet), "Pending audio packet")
    enqueue(pair, 2, bytes.fromhex("02 00 41 00") + b"de", queue=link + field("RadioLink.received"))
    require(pair.call("lmp_audio_queued", FIRST, result=True) == 5,
            "Pending and unread audio payload")
    pair.call("lmp_connection_command", DATA, budget=100000)
    delays(pair, 20, 2, 40)
    require(pair.factory.read(READY + field("Queue.count"), "I") == (3,),
            "Two audio packets and detach wakeup")
    require(pair.factory.read(PENDING, "II") == (PENDING, PENDING) and
            pair.factory.read(ALLOCATED, "B") == (0,), "Pending queue and frame released")
    require(pair.call("buffer_largest", rx_pool, result=True) == initial and
            pair.factory.read(used, "h") == (0,), "Restored RX pool and quota")
    require(event(pair) == bytes.fromhex("05 04 00 0800 13") and event(pair) == IDLE,
            "Audio disconnect notifications")
    return pair.results()


def test_timeout(elf, app):
    pair, _ = connected(elf, app, DecoderPort)
    for required, enabled in ((0, 0), (1, 4), (1, 0)):
        for cpu in pair.both:
            cpu.write(classic("state"), "I", 2)
            cpu.write(classic("encryption"), "B", enabled)
            cpu.write(at("hci_info", "default_policy"), "B", required << 6)
        pair.call("lmp_connection_timeout", FIRST, budget=100000)
        if required and not enabled:
            delays(pair, 20, 2, 40)
            require(event(pair) == bytes.fromhex("05 04 00 0800 08"), "Connection timed out")
            require(event(pair) == IDLE, "Timeout released radio")
        else:
            delays(pair)
            require(event(pair) is None, "No timeout")
    return pair.results()
