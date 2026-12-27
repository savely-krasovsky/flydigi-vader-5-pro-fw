"""Run Main's linked ARM client against the linked PI32v2 server."""

import sys
from pathlib import Path
from struct import pack

import unicorn as uc

from board import BOARD, CONTROLLER, TX, packet
from bus import COUNT, DIRECTION, EDGE, WAKE, SpiClock
from charging import CONFIG, DETECT, LVCMP, Charging
from controller_start import prepare_controller
from diff_dongle import check_hci
from diff_le import RADIOS, SLOTS
from diff_le_adv import PEER
from diff_reset import load_image
from files import entry
from first_boot import ADDRESS, FORMAT, TRIM, FirstBoot
from flash_port import SpiFlash
from host_radio import ATT, direct_report, input_notification, main_sample
from led import Lights
from machine import require
from nor import VM_DATA

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "main/tests"))
from elf import field, sym
from test_command import BUFFER, PACKET, Firmware


class Companion(SpiFlash, Lights, Charging):
    """One SI instance sharing the SPI, charger, record store and LED state."""


class ArmBus:
    """Couple the emulators at the GPIO and SPI registers, ignoring clock rates."""

    # Main drives CS on PA15 and the initial MOSI level on PB5.
    PA_ODR, PB_SET, PB_RESET = 0x4001080C, 0x40010C10, 0x40010C14
    SPI_STATUS, SPI_DATA = 0x40003C08, 0x40003C0C

    def __init__(self, cpu, si):
        self.si = si
        self.read = None
        self.selected = False
        self.received = None
        self.replies = bytearray()
        cpu.mem_map(0x40010000, 4096)
        cpu.mem_map(0x40003000, 4096)
        cpu.mem_write(self.PA_ODR, b"\0\x80")
        cpu.mem_write(self.SPI_STATUS, b"\3\0")
        for register in (self.PA_ODR, self.PB_SET, self.PB_RESET, self.SPI_DATA):
            cpu.hook_add(uc.UC_HOOK_MEM_WRITE, self.write, begin=register, end=register)
        cpu.hook_add(uc.UC_HOOK_MEM_READ, self.read_data, begin=self.SPI_DATA, end=self.SPI_DATA)

    @property
    def clocks(self):
        return len(self.replies)

    def write(self, cpu, access, address, width, value, data):
        if address == self.SPI_DATA:
            require(self.selected and self.received is None, "Clock or read sequence")
            self.received = self.si.clock(value & 255)
            self.replies.append(self.received)
        elif address == self.PA_ODR:
            self.selected = not value & (1 << 15)
            require(self.read is not None, "Main did not drive MOSI before CS")
            self.si.select(self.selected, self.read)
            if not self.selected:
                require(self.si.phase == 0 and self.received is None, "Early deselect")
                self.read = None
        elif value & (1 << 5):
            self.read = address == self.PB_SET

    def read_data(self, cpu, access, address, width, value, data):
        require(self.received is not None, "Read without clock")
        cpu.mem_write(address, self.received.to_bytes(width, "little"))
        self.received = None


def init_identity(arm):
    # Only the client runs on Main. Its settings store is uninitialized, so
    # device_init uses the default model. Supply a synthetic STM32 UID and
    # clear reset flags. Main supplies the prefix and replaces the first byte.
    for base in (0x1FFFF000, 0x40007000, 0x40021000):
        arm.cpu.mem_map(base, 4096)
    arm.cpu.mem_write(0x1FFFF7E8, b"\xf0"+bytes(range(11)))
    arm.call(sym("device_init"), limit=300000)
    info = arm.call(sym("device_info"))
    return info


def identify(arm, si):
    """Run Main's identity builder and exchange both firmware versions."""
    info = init_identity(arm)
    model = arm.cpu.mem_read(info+field("DeviceInfo.model"), 1)[0]
    serial = bytes(arm.cpu.mem_read(info+field("DeviceInfo.serial"), 13))
    version = info+field("DeviceInfo.main_version")
    require(model == 0x82 and serial == b"\x14\x20"+bytes(range(11)), "Main device identity")
    require(arm.call(sym("board_version"), version, BUFFER, model, limit=10000000) == 1,
            "Main rejected SI")
    require(si.requests[-1] == packet(0x23, b"\x28\x72\x82"+serial), "Main IDENTIFY frame")
    require(si.load(CONTROLLER+682, 13) == serial, "Main serial on SI")
    board = bytes(arm.cpu.mem_read(BUFFER, 2))
    require(board == b"\x05\x36", "SI version")
    return serial, board


def identity_queries(serial, version):
    """Flashplay sends the major version first, reversing the SPI order."""
    exchanges = ((b"\xa5\xa0\0\0", b"\xa5\xa0"+serial),
                 (b"\xa5\x01", b"\xa5\x01"+bytes(4)+version[::-1]+bytes(11)))
    return [(query, data+bytes([sum(data) & 255])) for query, data in exchanges]


class ScheduledCompanion(SpiClock, FirstBoot):
    """Clock one byte at a time while SI tasks keep their live contexts."""

    def __init__(self, elf=None, *, app=None):
        super().__init__(elf=elf, app=app)
        if elf is not None:
            load_image(self, elf)
        self.requests = []
        self.remaining = 0

    def mmio(self, address, width, write, value):
        result = super().mmio(address, width, write, value)
        if write and address == COUNT:
            self.remaining = value
        return result

    def select(self, active, read):
        require(self.regs[WAKE] & 1 and bool(self.regs[EDGE] & 1) == active,
                "Scheduled sample chip select")
        self.spi_select(active, read=read)

    def irq(self, line):
        self.spi_edge(line)


def check_scheduled_exchange(main, component, *, cold):
    """Connect a synthetic LE peer while the real ARM client drives SPI."""
    si = ScheduledCompanion(component)
    if cold:
        si.launch_without_profile(None, FORMAT + ADDRESS + TRIM, trim_address=VM_DATA+4)
        si.peer_bytes()
        si.checkpoints = None
        require(si.read(CONTROLLER+508, "I") == (0,), "Unexpected wireless host")
    else:
        si.advertise()

    arm = Firmware(Path(main).read_bytes())
    bridge = ArmBus(arm.cpu, si)
    serial, version = identify(arm, si)
    if cold:
        # Only IDENTIFY carries the serial. SELECT accepts the serial
        # argument in the client API but leaves it out of the SPI frame.
        address = arm.call(sym("device_info")) + field("DeviceInfo.serial")
        si.next_frame()
        require(arm.call(sym("board_select"), 4, 1, address, len(serial), limit=10000000) == 1,
                "Main could not select Flashplay")
        require(si.requests[-1] == packet(0x20, b"\x04\x01"), "Main SELECT frame")
        check_hci([(kind, data) for kind, data in si.next_frame() if kind != "led"], 20, 1)
        require(si.read(SLOTS, "I") == (RADIOS,), "Flashplay advertiser after SELECT")
    saved = si.contents()
    arm.call(sym("status_mode"), 6)  # CONNECTION_FLASHPLAY
    arm.call(sym("status_percent"), 77)
    inputs = PACKET + 128
    output = inputs + field("Inputs.output")
    arm.cpu.mem_write(inputs, bytes(field("Inputs")))

    def controls(member, value):
        arm.cpu.mem_write(inputs + field("Inputs.controls."+member), value)

    controls("buttons", pack("<I", 0x04AC0088))
    controls("buttons_valid", b"\1")
    controls("lt", bytes((81, 44)))
    controls("gyro", pack("<6h", -946, 695, -25, 451, -123, 252))
    controls("imu_valid", b"\1")

    def exchange(axis):
        controls("sticks", pack("<4h", (axis-128)*256, 101*256, 100*256, 64*256))
        arm.call(sym("companion_reports_update"), inputs, limit=50000)
        sample = main_sample(axis)
        require(arm.cpu.mem_read(output, 24) == sample, "Main raw report")
        before = si.cpu.get_reg("irq_entries")
        require(arm.call(sym("board_exchange"), output, BUFFER, 0, limit=10000000) == 1,
                "Scheduled board exchange")
        require(si.requests[-1] == packet(0x24, sample) and si.load(CONTROLLER+944, 24) == sample,
                "ARM sample and scheduled SI reception")
        report = arm.cpu.mem_read(BUFFER, 10)
        require(report == si.load(TX+4, 10) and report[8:] == b"\x29\x8a", "LE motors to ARM")
        require(si.cpu.get_reg("irq_entries") == before+4 and si.regs[DIRECTION] & 32,
                "SPI interrupts and MISO release")

    def step():
        return [(kind, data) for kind, data in si.next_frame() if kind != "led"]

    def receive(bank, value):
        si.prepare_rx(bank, 2, pack("<HH", len(value), ATT)+value)
        si.radio_interrupt()
        return step()

    def complete(count):
        si.complete_tx(range(count))
        si.radio_interrupt()
        event = pack("<BBBHH", 0x13, 5, 1, 0x50, count)
        require(step() == [(4, event)], "HCI completion count")

    si.prepare_connect(PEER, 1)
    si.radio_interrupt()
    require(not step(), "Connection startup")
    revision = bytes.fromhex("50000c00080004000b")+b"7.2.2.8"
    require(receive(1, b"\x0a\x0e\0") == [(2, revision)], "GATT Main version")
    require(si.tx_payload(0) == revision[4:], "Main version in the TX bank")
    complete(1)
    require(not receive(0, b"\x52\x27\0\x11\x29\x8a"), "Motor write command")
    exchange(31)
    # The slow argument selects the setup delay only for a read-only poll.
    for slow in (0, 1):
        before = si.cpu.get_reg("irq_entries")
        require(arm.call(sym("board_exchange"), 0, BUFFER, slow, limit=10000000) == 1,
                "Main poll on running SI")
        require(arm.cpu.mem_read(BUFFER+8, 2) == b"\x29\x8a", "Polled LE motor response")
        require(si.cpu.get_reg("irq_entries") == before+3 and si.regs[DIRECTION] & 32,
                "Read-only interrupt count and MISO release")
    require(receive(1, pack("<BHH", 18, 41, 1)) == [(2, bytes.fromhex("500005000100040013"))],
            "UART subscription response")
    require(not step(), "Parameter update")
    complete(2)
    # The two queries take different reply paths and fill both TX banks.
    for bank, (query, response) in enumerate(identity_queries(serial, version)):
        require(not receive(bank, b"\x52\x27\0"+query), "Unexpected Write Command response")
        require(si.tx_payload(bank) == input_notification(response), "Flashplay identity TX bank")
    complete(2)
    require(not receive(0, b"\x52\x27\0\xac\x01"), "Direct input mode")
    status = input_notification(bytes.fromhex("acc011223344ffff0d000101008269003605fd10"))
    exchange(38)
    require(not step() and si.notifications() == [status], "Mode command owns first frame")
    exchange(41)
    require(not step() and si.notifications() == [status, direct_report(41)],
            "ARM raw controls to LE transmit banks")
    require(si.contents() == saved, "Flashplay traffic changed NOR")
    requests = 5 if cold else 4
    require(bridge.clocks == 64 * requests + 2 * 32 and len(si.requests) == requests,
            "Scheduled exchange size")
    startup = "cold boot" if cold else "saved profile"
    print(f"Main ARM and scheduled SI exchanged {bridge.clocks} SPI bytes with LE identity "
          f"and input ({startup})")


def flashplay_identity(si, request, serial, version):
    """Observe the host notification before passing control to the LE radio."""
    si.hook(si.symbols["att_notify_input"], lambda address, size, *_:
            si.event("notify", si.load(address, size)))
    si.write(CONTROLLER+1326, "B", 1)  # HID profile
    si.write(CONTROLLER+91, "B", 1)  # Input notifications enabled
    si.write(CONTROLLER+5, "B", 0)  # No outstanding replies

    exchanges = identity_queries(serial, version)
    for value, data in exchanges:
        si.write(request, "4HBH", 0x2050, 7 + len(value), 3 + len(value), 4, 0x52, 0x27)
        si.store(request+11, value)
        si.call("host_acl", request, 11 + len(value))
        require(si.events == [("notify", data)],
                "Flashplay identity differs from the Main exchange")
    return len(exchanges)


def check_uploads(arm, si, bridge, call, gradient):
    # Upload.next and Upload.used start at offsets 6 and 8.
    animation_progress, color_progress = BOARD + 60 + 6, BOARD + 76 + 6

    # Main rejects empty transfers before touching chip select.
    clocks = bridge.clocks
    for name in ("upload_animation", "upload_colors"):
        require(not call(name, PACKET, 0), "Empty upload")
    require(bridge.clocks == clocks and bridge.read is None and not bridge.selected,
            "Idle bus after empty uploads")

    # Stop a colour transfer at its first acknowledgement. Use Main's
    # slow transport and check the chunk against its uploader below.
    colors = bytes(range(30))
    first = packet(0x33, bytes([0, 2, 24]) + colors[:24])
    arm.cpu.mem_write(PACKET, first)
    call("display_bus_transfer_slow", PACKET, 32, BUFFER, 32)
    require(arm.cpu.mem_read(BUFFER, 32) == packet(0x33, b"\0"), "First colour chunk")
    require(si.read(color_progress, "BxH") == (1, 24), "Partial colour transfer")
    require(si.waveform is None, "No LED output for a partial strip")

    # Send a different brightness so a no-op cannot pass the replacement test.
    pattern = gradient[:6] + bytes([55]) + gradient[7:]
    arm.cpu.mem_write(PACKET, pattern)
    require(call("upload_animation", PACKET, len(pattern)) == 1, "Profile chunks")
    require(si.cpu.peek(si.symbols["patterns"], len(pattern)) == pattern, "Stored profile")
    require(si.read(color_progress, "BxH") == (1, 24), "Independent upload cursors")
    require(si.read(animation_progress, "BxH") == (0, 0), "Animation cursor released")

    # Starting again at chunk zero clears the interrupted upload.
    # Main stops on SI's rejection, then a fresh attempt can complete.
    arm.cpu.mem_write(PACKET, colors)
    start = len(si.requests)
    require(not call("upload_colors", PACKET, len(colors)), "Interrupted colour request")
    require(si.requests[start:] == [first], "Main stops after the rejected index")
    require(si.load(TX, 32) == packet(0x33, b"\xff"), "Rejected colour chunk")
    require(si.read(color_progress, "BxH") == (0, 0) and si.waveform is None,
            "Reject without committing a partial strip")
    require(call("upload_colors", PACKET, len(colors)) == 1, "Colour chunks")
    last = packet(0x33, bytes([1, 2, 6]) + colors[24:])
    require(si.requests[start + 1:] == [first, last], "Retry both chunks and pad the last")
    require(si.read(color_progress, "BxH") == (0, 0), "Colour cursor released")
    require(si.cpu.peek(CONTROLLER + 1928, 30) == colors, "Strip data")
    expected = bytes(0xFC if b == "1" else 0xC0 for x in colors for b in f"{x:08b}")
    require(si.waveform == expected + b"\0", "SPI2 waveform")


def check(main, component):
    arm = Firmware(Path(main).read_bytes())
    si = Companion(elf=component, queue_events=True, seed=False, mock_records=False)
    require(si.call("vm_start", budget=500000) == 0, "VM initialization")
    si.cycles.clear()
    si.start_leds()
    si.start()
    bridge = ArmBus(arm.cpu, si)

    record = arm.call(sym("default_lighting"), 130, BUFFER)
    size = int.from_bytes(arm.cpu.mem_read(BUFFER, 2), "little")
    require(arm.call(sym("decode_lighting"), record, size, BUFFER, limit=50000) == 1,
            "Main failed to decode the default profile")
    gradient = bytes(arm.cpu.mem_read(BUFFER, 320))
    require(gradient == si.cpu.peek(si.symbols["patterns"], 320),
            "SI's power-on gradient differs from Main's default")

    def call(name, *args):
        # Let Main run the real setup and turnaround delay loops.
        return arm.call(sym(name), *args, limit=10000000)

    main_serial, si_version = identify(arm, si)
    serial = arm.call(sym("device_info")) + field("DeviceInfo.serial")
    require(si.cycles, "Model did not reach SPI0")
    model_cycles = len(si.cycles)

    # Read Firmware Revision from a synthetic LE peer after Main has
    # sent its BCD version to SI through the physical SPI register model.
    request = 0x18c00
    profile, = si.read(CONTROLLER+1326, "B")
    si.write(CONTROLLER+1326, "B", 1)
    si.write(request, "4HBH", 0x2050, 7, 3, 4, 10, 14)
    si.call("host_acl", request, 11)
    require(si.events == [("hci", 2, bytes.fromhex("50 00 0c 00 08 00 04 00 0b")+b"7.2.2.8")],
            "GATT firmware revision differs from the version provided by Main")
    si.write(CONTROLLER+1326, "B", profile)

    clocks = bridge.clocks
    require(call("board_select", 1, 1, serial, 14) == 0 and bridge.clocks == clocks,
            "Invalid serial length clocked a SELECT request")
    require(call("board_select", 1, 1, serial, 13) == 1, "Select Switch")
    require(si.requests[-1] == packet(0x20, b"\x01\x01"), "SELECT sends only group and action")
    require(si.take_event() == 0x400007, "Bluetooth task did not receive the connect event")
    si.call("task_launch", 0x1DF0210, si.symbols["stack_name"])
    si.call("task_launch", 0x1DF0200, si.symbols["controller_name"])
    host, event_pool = 0x18600, 0x18700
    si.call("buffer_init", event_pool, 512)
    si.write(CONTROLLER+508, "I", host)
    si.write(host, "III", event_pool, event_pool, 1)
    si.write(0xE570, "I", si.symbols["h4_controller"])
    prepare_controller(si)
    si.write(CONTROLLER+88, "B", 0x2A)
    si.write(CONTROLLER+440, "B", 1)
    require(call("board_pair", 2) == 1 and si.events[-1] == ("reset",), "Pairing")
    require(si.read(0xE574, "B") == (1,), "Controller task was not notified")
    require(si.call("task_wait", 0x7200) == 13 and si.read(0x7200, "I") == (255,),
            "Controller worker message")
    pool, = si.read(si.symbols["hci_controller"]+8, "I")
    first, = si.read(pool, "I")
    require(si.load(first+20, 8) == bytes.fromhex("06000604032a0013"), "Queued HCI disconnect")
    si.call("workers_run", si.symbols["controller_workers"], budget=15000)
    require(si.read(0xE574, "B") == (0,) and si.call("packet_pool_empty", pool), "HCI worker idle")
    event = si.call("buffer_pop", event_pool)
    # This simulated connection has no live radio link. HCI reports status 2.
    require(event and si.load(event, 7) == bytes.fromhex("06 0f 04 02 01 0604"),
            "Disconnect command status")
    si.call("buffer_release", event)
    require(len(si.cycles) > model_cycles, "Pairing did not reach SPI0")
    model = entry(21, bytes(16) + bytes([130]) + bytes(15))
    mode = entry(121, b"\x53\x12\x00\x01")
    require(si.load(VM_DATA + 4, len(model + mode)) == model + mode, "Persistent model and pairing")
    arm.cpu.mem_write(PACKET, b"\x33\x02\x01\x04\x03")
    require(call("board_display", PACKET) == 1, "Indicator")
    require(si.read(CONTROLLER + 9, "B") == (4,), "Switch pairing indicator")
    require(si.read(CONTROLLER + 1960, "II") == (0, 0), "Looping indicator")
    output = bytes(range(24))
    arm.cpu.mem_write(PACKET, output)
    si.write(CONTROLLER + 34, "B", 184)
    si.write(CONTROLLER + 444, "B", 1)  # HID ready
    si.call("rumble_update", 47, 6)
    for tick in range(1, 11):
        si.call("gamepad_service", budget=180000)
        left, right = si.read(CONTROLLER+58, "BB")
        require(left == (204 if tick < 10 else 88) and right == (204 if tick < 5 else 55),
                f"Motor startup at frame {tick}")
    si.pins[1] &= ~(1 << 11)
    for tx, slow in ((PACKET, 0), (0, 0), (0, 1)):
        require(call("board_exchange", tx, BUFFER, slow) == 1, "Exchange")
        require(si.cpu.peek(CONTROLLER + 944, 24) == output, "Main sample")
        report = bytes([0x33, 16, 0, 0, 0, 0, 0, 0, 88, 55])
        require(arm.cpu.mem_read(BUFFER, 10) == report, "Board report")

    si.call("gamepad_sample")
    require(si.read(CONTROLLER + 12, "BB") == (22, 23), "Mapped analog triggers")
    # Main sends 05 06 07 08. Up, Down, Start, LB and Home reach the SI state.
    require(si.read(CONTROLLER + 288, "I") == (0x1A210,), "Mapped Main buttons")

    check_uploads(arm, si, bridge, call, gradient)

    # Follow the comparator into byte six of the report Main receives.
    def check_link(expected, transport=0x30, power=0):
        require(call("board_exchange", 0, BUFFER, 0) == 1, "Cable poll")
        pairing, *_, contact, link = arm.cpu.mem_read(BUFFER, 7)
        require(pairing & 0xf0 == transport, "Pairing transport")
        require((contact, link) == (power, expected), "Power contact and cable state")

    si.write(CONFIG, "6BH", 1, 0, 8, 2, 3, 0, 0)
    si.write(CONTROLLER + 756, "I", CONFIG)
    si.p33.regs[LVCMP] = DETECT
    si.call("charger_input_wake")
    for _ in range(50):
        si.poll()
    check_link(0)
    si.poll()
    check_link(1)
    si.write(CONTROLLER + 328, "I", 128)
    # USB host mode changes the pairing nibble first. Its link value
    # becomes visible once the link bit is set. The two active-low power
    # contacts travel in a separate byte, with PA8 taking precedence.
    check_link(1, 0x10)
    si.write(CONTROLLER + 224, "B", 1)
    port = si.pins[0]
    for contacts, power in ((0, 0), (2, 2), (3, 1), (1, 1)):
        si.pins[0] = port & ~(contacts << 8)
        check_link(2, 0x10, power)
    si.pins[0] = port
    si.write(CONTROLLER + 224, "B", 0)
    si.write(CONTROLLER + 328, "I", 0)
    si.p33.regs[LVCMP] = 0
    si.call("charger_input_wake")
    si.poll()
    check_link(0)

    seen = [request[2] for request in si.requests]
    require(len(seen) == 23 and si.polls == 10, "Unexpected transfer count")
    require(bridge.clocks == 64 * len(seen) + 32 * si.polls, "SPI transfer sizes")
    require(si.cpu.get_reg("irq_entries") == 4 * len(seen) + 3 * si.polls, "SI interrupt count")
    # Command 33 runs in the SPI1 IRQ. The wait returns an interrupt
    # error, so the transfer does not consume the initial token.
    require(si.tokens == 1, "Unexpected LED semaphore wait in IRQ")
    si.finish_leds()
    require(si.tokens == 2, "LED completion")
    require(set(seen) == {0x20, 0x22, 0x23, 0x24, 0x31, 0x32, 0x33}, "Incomplete command set")
    replies = flashplay_identity(si, request, main_serial, si_version)
    print(f"Main ARM to SI PI32v2 ({component}): {len(seen)} requests, {si.polls} polls, "
          f"{bridge.clocks} bytes clocked, {si.cpu.get_reg('irq_entries')} IRQs, "
          f"{len(si.cycles)} SPI0 register accesses, {replies} Flashplay replies")


if __name__ == "__main__":
    check(*sys.argv[1:])
    if Path(sys.argv[2]).name == "application.elf":
        for cold in (False, True):
            check_scheduled_exchange(*sys.argv[1:], cold=cold)
