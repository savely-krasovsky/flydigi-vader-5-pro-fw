"""Select Flashplay over Main SPI after an erased-store boot and exercise HID over LE."""

from copy import deepcopy
from struct import pack

from board import CONTROLLER, packet
from diff_dongle import check_hci, compare_state
from diff_flashplay import DELAY
from diff_le import RADIOS, SLOTS
from diff_le_adv import PEER
from host_radio import ATT, TX
from le_callbacks import CALLBACKS
from machine import require


def check_contacts(data, frame, pressed):
    require(len(data) == 23 and data[:7] == pack("<HHBH", 19, ATT, 0x1B, 23),
            "HID input notification")
    # The cursor slows down for four frames after centering. Both contacts
    # have three release reports. Unused slots retain their workspace bytes.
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
    pointers = deepcopy(pointers)
    if pointers.fields:
        pointers.bind(RADIOS+476, CALLBACKS, rebuilt.symbols["le_link_callbacks"])

    def step(poll=None):
        if poll is None:
            trace = original.next_frame()
            require(trace == rebuilt.next_frame(), "Flashplay HCI and LEDs")
        else:
            sample, steps, levels = poll
            trace, reply, delay = original.timed_transaction(sample, steps)
            require(delay == 0 and (trace, reply, delay) == rebuilt.timed_transaction(sample, steps),
                    "Flashplay HCI, LEDs, DMA timing and overlapping SPI reply")
            require(reply == packet(0x24, reply[4:31]) and reply[12:14] == levels,
                    "Main sampled a single changed motor")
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
        for cpu in pair:
            cpu.complete_tx(range(count))
        interrupt()
        return [(4, pack("<BBBHH", 0x13, 5, 1, 0x50, count))]

    for cpu in pair:
        require(cpu.read(CONTROLLER+508, "I") == (0,), "Host started before SELECT")
        require(cpu.transaction(packet(0x20, b"\x04\x01")) == packet(0x20, b"\x01"),
                "Main SELECT Flashplay")
    compare_state(*pair, pointers)
    check_hci(step(), 20, 1)
    require(original.read(SLOTS, "I") == (RADIOS,), "Active advertiser")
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
        reply = original.transaction(sample)
        require(reply == rebuilt.transaction(sample) == packet(0x24, reply[4:31]) and
                reply[12:14] == expected, f"Main feedback {expected.hex()}")
        compare_state(*pair, pointers)

    def consume(length):
        def pending(cpu):
            return cpu.read(CONTROLLER+57, "B")[0]

        require(pending(original) == pending(rebuilt) == length, "Flashplay command pending")
        require(not step(), "Consume the pending command without moving contacts")
        require(pending(original) == pending(rebuilt) == 0, "Flashplay command applied")

    # Hold both motors on button zero. This binding publishes its two
    # levels in interruptible stores. Sample one old and one new output
    # on both press and release, at the same guest step in both images.
    bind(bank=0, motor=0)
    require(not step(), "Feedback profile write command")
    polls = {1: (537, bytes((73, 0))), 2: (522, bytes((0, 73)))}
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
        poll = (sample, *polls[frame]) if frame in polls else None
        require(events == step(poll), f"HCI completions in frame {frame}")
        if frame == 4:
            consume(20)
        require(original.read(DELAY, "B") == rebuilt.read(DELAY, "B") == (max(27-frame, 0),),
                "Touch startup delay")
        pending = 28 <= frame <= 48
        bank, spare = original.read(TX, "2I")
        require(bool(bank) == pending and not spare and
                original.read(CONTROLLER+5, "B") == (pending,), "Outstanding HID report")
        if pending:
            data = original.tx_payload(0)
            require(data == rebuilt.tx_payload(0), "Complete report including unused contacts")
            check_contacts(data, frame, pressed)

    # With both sticks centered, issue two direct updates. During the
    # first, SPI wins immediately before the conditional block. During
    # the second, the four instructions of that block run before SPI.
    def direct_update(cpu, bank, motors, steps):
        prepare_att(cpu, bank, b"\x52\x27\0\x11" + motors)

        def advance():
            cpu.radio_interrupt()
            return cpu.next_frame()

        return cpu.timed_transaction(sample, steps, advance)

    previous = bytes(2)
    updates = ((b"\x29\x8a", 15224, 0, bytes(2)), (b"\x19\x06", 15206, 4, b"\x19\x06"))
    for bank, (motors, steps, delay, expected) in enumerate(updates):
        check_feedback(sample, previous)
        trace, reply, irq_delay = direct_update(original, bank, motors, steps)
        require((trace, reply, irq_delay) == direct_update(rebuilt, bank, motors, steps),
                "Direct command HCI, LEDs, SPI timing and reply")
        require(all(kind == "led" for kind, _ in trace) and irq_delay == delay and
                reply == packet(0x24, reply[4:31]) and reply[12:14] == expected,
                "Main observed direct motor publication")
        compare_state(*pair, pointers)
        check_feedback(sample, motors)
        consume(3)
        previous = motors

    require(original.contents() == rebuilt.contents() == saved, "Flashplay changed cold NOR")
    print("Cold Flashplay, 51 Main samples, four overlapping polls and 21 HID reports match")
