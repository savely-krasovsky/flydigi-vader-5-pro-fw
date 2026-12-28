"""Select Flashplay over Main SPI after an erased-store boot and exercise HID over LE."""

from copy import deepcopy
from struct import pack

from addresses import at
from board import controller, packet
from host_radio import ATT, TX, input_notification
from le_callbacks import CALLBACKS
from loop_io import becomes
from machine import require
from test_diff_dongle import check_hci, compare_state
from test_diff_flashplay import DELAY
from test_diff_le import RADIOS, SLOTS
from test_diff_le_adv import PEER

MOTORS = at("board", "left")
HID_HEADER = pack("<HHBH", 19, ATT, 0x1B, 23)


def clear_unused_contacts(cpu):
    """Clear the unused slots of each touch report. The firmware sends what the
    stack had there, which depends on the frames of each image."""
    def clear(report, *_):
        used = 5 * cpu.load(report + 15, 1)[0]
        cpu.store(report + used, bytes(15 - used))

    cpu.observe_call("flashplay_send_touch", clear)


def check_contacts(data, frame, pressed):
    require(len(data) == 23 and data.startswith(HID_HEADER),
            "HID input notification")
    # The cursor slows down for four frames after centering. Both contacts
    # have three release reports.
    if frame < 42:
        y = 827 if pressed else 467
    else:
        y = (737, 692, 669, 658, 658, 658, 658)[frame-42]
    contact = pack("<BHH", 3 if frame < 46 else 0, 1051, y)
    if frame < 45:
        contact += pack("<BHH", 7 if pressed else 4, 346, 3447)
    require(data[7:7+len(contact)] == contact and data[-1] == len(contact)//5,
            f"Touch contacts in frame {frame}")


def compare_flashplay(original, rebuilt, pointers):
    pair = original, rebuilt
    saved = original.contents()
    regular = overlapping = hid_reports = 0
    pointers = deepcopy(pointers)
    if pointers.fields:
        pointers.bind(at("le_controller", "exchange.radios[0].callbacks"), CALLBACKS,
                      rebuilt.symbols["le_link_callbacks"])

    def step(poll=None):
        nonlocal overlapping
        if poll is None:
            trace = original.next_frame()
            require(trace == rebuilt.next_frame(), "Flashplay HCI and LEDs")
        else:
            overlapping += 1
            sample, first, both = poll
            trace, reply, _ = original.timed_transaction(sample, becomes(original, MOTORS, first))
            require(reply == packet(0x24, reply[4:31]) and reply[12:14] == first,
                    "Main sampled a single changed motor")
            # Ours changes the pair with interrupts off, so Main gets both.
            whole = packet(0x24, reply[4:12] + both + reply[14:31])
            require((trace, whole) ==
                    rebuilt.timed_transaction(sample, becomes(rebuilt, MOTORS, first))[:2],
                    "Flashplay HCI, LEDs and overlapping SPI reply")
            # The frame that was sent stays in the buffer.
            original.store(at("main_tx"), whole)
        compare_state(*pair, pointers)
        return [(kind, data) for kind, data in trace if kind != "led"]

    def interrupt():
        for cpu in pair:
            cpu.radio_interrupt()
        compare_state(*pair, pointers)

    def prepare_att(cpu, bank, att):
        cpu.prepare_rx(bank, 2, pack("<HH", len(att), ATT) + att)

    def receive(bank, att):
        for cpu in pair:
            prepare_att(cpu, bank, att)
        interrupt()

    def complete(count):
        nonlocal hid_reports
        # Count each completed HID bank once, excluding UART and control packets.
        hid_reports += sum(original.tx_payload(i).startswith(HID_HEADER) for i in range(count))
        for cpu in pair:
            cpu.complete_tx(range(count))
        interrupt()
        return [(4, pack("<BBBHH", 0x13, 5, 1, 0x50, count))]

    for cpu in pair:
        clear_unused_contacts(cpu)
        require(cpu.read(controller("host"), "I") == (0,), "Host started before SELECT")
        require(cpu.transaction(packet(0x20, b"\x04\x01")) == packet(0x20, b"\x01"),
                "Main SELECT Flashplay")
    compare_state(*pair, pointers)
    check_hci(step(), 20, 1)
    require(original.read(SLOTS, "I") == (original.at(RADIOS),), "Active advertiser")
    for cpu in pair:
        cpu.prepare_connect(PEER, 1)
    interrupt()
    require(not step(), "Connect before HID subscription")

    # Enable the HID input CCCD, leaving the vendor UART unsubscribed.
    response = pack("<HHB", 1, ATT, 0x13)
    receive(1, pack("<BHH", 0x12, 25, 1))
    require(step() == [(2, pack("<HH", 0x50, 5) + response)],
            "HID Write Response")
    require(not step(), "Connection parameter request delay")
    for cpu in pair:
        require(cpu.tx_payload(0) == response and
                cpu.tx_payload(1) == pack("<HHBB5H", 12, 5, 0x12, 1, 8, 9, 9, 99, 600),
                "Write Response and parameter request in TX banks")
    require(complete(2) == step(), "Two completed packets")

    def bind(bank, motor):
        binding = bytes((0x55, 0, 0, 1, 0, 1, 73, 0, motor)) + b"\xff"*10
        att = b"\x52\x27\0" + binding + bytes([sum(binding) & 255])
        receive(bank, att)

    def check_feedback(sample, expected):
        nonlocal regular
        regular += 1
        reply = original.transaction(sample)
        require(reply == rebuilt.transaction(sample) == packet(0x24, reply[4:31]) and
                reply[12:14] == expected, f"Main feedback {expected.hex()}")
        compare_state(*pair, pointers)

    def consume(length):
        def pending(cpu):
            return cpu.read(controller("flashplay_length"), "B")[0]

        require(pending(original) == pending(rebuilt) == length, "Flashplay command pending")
        require(not step(), "Consume the pending command without moving contacts")
        require(pending(original) == pending(rebuilt) == 0, "Flashplay command applied")

    # Hold both motors on button zero. The factory code publishes the two
    # levels in interruptible stores. Ask for them on both press and release,
    # right after the first of the two stores.
    bind(bank=0, motor=0)
    require(not step(), "Feedback profile write command")
    polls = {1: bytes((73, 0)), 2: bytes((0, 73))}
    levels = bytes((73, 73))
    previous = bytes(2)
    for frame in range(51):
        events = complete(1) if 29 <= frame <= 49 else []
        pressed = frame < 42 and frame % 2 == 1
        x = 128 if frame >= 42 else 248 if pressed else 8
        sample = packet(0x24, bytes((74, x, 128, 128, 128, pressed)) + bytes(18))
        if frame == 4:
            bind(bank=1, motor=1)
            levels = bytes((73, 0))
        check_feedback(sample, previous)
        previous = levels if pressed else bytes(2)
        poll = (sample, polls[frame], previous) if frame in polls else None
        require(events == step(poll), f"HCI completions in frame {frame}")
        if frame == 4:
            consume(20)
        require(original.read(DELAY, "B") == rebuilt.read(DELAY, "B") == (max(27-frame, 0),),
                "Touch startup delay")
        pending = 28 <= frame <= 48
        bank, spare = original.read(TX, "2I")
        require(bool(bank) == pending and not spare and
                original.read(controller("le_outstanding"), "B") == (pending,),
                "Outstanding HID report")
        if pending:
            data = original.tx_payload(0)
            require(data == rebuilt.tx_payload(0), "Complete touch report")
            check_contacts(data, frame, pressed)

    # With both sticks centered, issue two direct updates. SPI completes when
    # the first command is in the mailbox but not applied yet, and right after
    # the second one is applied.
    def direct_update(cpu, bank, motors, address, data):
        prepare_att(cpu, bank, b"\x52\x27\0\x11" + motors)

        def advance():
            cpu.radio_interrupt()
            return cpu.next_frame()

        return cpu.timed_transaction(sample, becomes(cpu, address, data), advance)[:2]

    previous = bytes(2)
    updates = ((b"\x29\x8a", controller("flashplay_length"), b"\x03", bytes(2)),
               (b"\x19\x06", MOTORS, b"\x19\x06", b"\x19\x06"))
    for bank, (motors, address, data, expected) in enumerate(updates):
        check_feedback(sample, previous)
        overlapping += 1
        trace, reply = direct_update(original, bank, motors, address, data)
        require((trace, reply) == direct_update(rebuilt, bank, motors, address, data),
                "Direct command HCI, LEDs and SPI reply")
        require(all(kind == "led" for kind, _ in trace) and
                reply == packet(0x24, reply[4:31]) and reply[12:14] == expected,
                "Main observed direct motor publication")
        compare_state(*pair, pointers)
        check_feedback(sample, motors)
        consume(3)
        previous = motors

    # Keep Right, A and B held across a live profile output change.
    # Subscribe to the UART for the acknowledgements and direct reports.
    receive(0, pack("<BHH", 0x12, 41, 1))
    require(step() == [(2, pack("<HH", 0x50, 5) + response)] and not step(),
            "UART subscription response without a second parameter request")
    for cpu in pair:
        require(cpu.tx_payload(0) == response and not cpu.read(TX+4, "I")[0], "UART response")
    require(complete(1) == step(), "UART subscription completion")

    def notifications(*expected):
        for cpu in pair:
            banks = cpu.read(TX, "II")
            require(tuple(map(bool, banks)) == (len(expected) >= 1, len(expected) == 2) and
                    cpu.read(controller("le_outstanding"), "B") == (len(expected),),
                    "Output banks and credits")
            actual = tuple(cpu.tx_payload(i) for i in range(len(expected)))
            require(actual == expected, f"Profile output {actual!r} != {expected!r}")

    def contacts(down):
        # Default bindings in button order, portrait and model jitter.
        positions = ((177, 143), (173, 87), (113, 228))
        values = [pack("<BHH", 4*i + (3 if down else 0), 4095 - 16*y - 5, 16*x + 7)
                  for i, (x, y) in enumerate(positions)]
        return HID_HEADER + b"".join(values) + b"\x03"

    def held(x, y):
        axes = bytes((128, 128, x, y))
        buttons = bytes([0x32])
        check_feedback(packet(0x24, bytes([74]) + axes + buttons + bytes(18)), bytes(2))
        return input_notification(axes + buttons + bytes(13) + b"\xfe\0")

    def set_output(bank, mode, completed, *prior):
        command = bytes((0x41, mode)) + bytes(17)
        checksum = sum(command)
        receive(bank, b"\x52\x27\0" + command + bytes([checksum]))
        require(step() == completed, "Profile output command")
        notifications(*prior, input_notification(bytes((0xaa, 0xcc, 0, checksum))))
        require(original.read(controller("flashplay_length"), "B") == (20,) and
                original.read(controller("mapping.output"), "B") == (mode,),
                "Published profile output")
        require(complete(len(prior)+1) == step() and
                original.read(controller("flashplay_length"), "B") == (0,),
                "Consume profile command without sending another report")
        notifications()
        require(not step(), "First service in the new output mode")

    direct = held(228, 63)
    require(not step(), "First three contacts")
    for _ in range(3):
        notifications(contacts(True))
        require(complete(1) == step(), "Touch repeat completion")
    notifications()
    set_output(1, 2, [])
    notifications(direct, contacts(False))

    # The input task runs once before the host applies the change back
    # to touch. It sends the new right stick position without a second
    # release. Held contacts then return without another button press.
    direct = held(28, 192)
    set_output(0, 0, complete(2), direct)
    notifications(contacts(True))
    check_feedback(sample, bytes(2))
    for _ in range(3):
        require(complete(1) == step(), "Normal touch release")
        notifications(contacts(False))
    require(complete(1) == step(), "Last touch completion")
    notifications()

    require(original.contents() == rebuilt.contents() == saved, "Flashplay changed cold NOR")
    inputs = regular + overlapping
    require((inputs, overlapping, hid_reports) == (62, 4, 29), "Cold Flashplay traffic counts")
    print(f"Cold Flashplay, 1 SELECT, {inputs} input transfers (0x24, {overlapping} overlapping) "
          f"and {hid_reports} HID reports match")
