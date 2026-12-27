"""Run Main's linked ARM client against the linked PI32v2 server."""

import sys
from pathlib import Path

import unicorn as uc

from board import CONTROLLER
from charging import CONFIG, DETECT, LVCMP, Charging
from controller_start import prepare_controller
from files import entry
from flash_port import SpiFlash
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
        self.clocks = 0
        cpu.mem_map(0x40010000, 4096)
        cpu.mem_map(0x40003000, 4096)
        cpu.mem_write(self.PA_ODR, b"\0\x80")
        cpu.mem_write(self.SPI_STATUS, b"\3\0")
        for register in (self.PA_ODR, self.PB_SET, self.PB_RESET, self.SPI_DATA):
            cpu.hook_add(uc.UC_HOOK_MEM_WRITE, self.write, begin=register, end=register)
        cpu.hook_add(uc.UC_HOOK_MEM_READ, self.read_data, begin=self.SPI_DATA, end=self.SPI_DATA)

    def write(self, cpu, access, address, width, value, data):
        if address == self.SPI_DATA:
            require(self.selected and self.received is None, "Clock or read sequence")
            self.received = self.si.clock(value & 255)
            self.clocks += 1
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


def flashplay_identity(si, request, serial, version):
    """Observe the host notification before passing control to the LE radio."""
    si.hook(si.symbols["att_notify_input"], lambda address, size, *_:
            si.event("notify", si.load(address, size)))
    si.write(CONTROLLER+1326, "B", 1)  # HID profile
    si.write(CONTROLLER+91, "B", 1)  # Input notifications enabled
    si.write(CONTROLLER+5, "B", 0)  # No outstanding replies

    # The version arrives little endian over SPI. Flashplay puts the
    # major octet first and includes the version in a 20-byte reply.
    exchanges = ((b"\xa5\xa0\0\0", b"\xa5\xa0" + serial),
                 (b"\xa5\x01", b"\xa5\x01" + bytes(4) + version[::-1] + bytes(11)))
    for value, data in exchanges:
        si.write(request, "4HBH", 0x2050, 7 + len(value), 3 + len(value), 4, 0x52, 0x27)
        si.store(request+11, value)
        si.call("host_acl", request, 11 + len(value))
        require(si.events == [("notify", data + bytes([sum(data) & 255]))],
                "Flashplay identity differs from the Main exchange")
    return len(exchanges)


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

    arm.stub(sym("device_info"), lambda: PACKET, 0)
    serial = PACKET + field("DeviceInfo.serial")
    version = PACKET + field("DeviceInfo.main_version")
    arm.cpu.mem_write(version, b"\x28\x72")
    arm.cpu.mem_write(serial, bytes(range(13)))
    require(call("board_version", version, BUFFER, 130) == 1, "Main rejected SI")
    si_version = bytes(arm.cpu.mem_read(BUFFER, 2))
    main_serial = bytes(arm.cpu.mem_read(serial, 13))
    require(si_version == b"\x05\x36", "SI version")
    require(si.cpu.peek(CONTROLLER + 682, 13) == main_serial == bytes(range(13)), "Serial")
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

    require(call("board_select", 1, 1, serial, 13) == 1, "Select Switch")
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
    si.call("rumble_update", 47, 6)
    for _ in range(10):
        si.call("rumble_tick")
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

    # Send a different brightness so a no-op cannot pass the replacement test.
    pattern = gradient[:6] + bytes([55]) + gradient[7:]
    arm.cpu.mem_write(PACKET, pattern)
    require(call("upload_animation", PACKET, len(pattern)) == 1, "Profile chunks")
    require(si.cpu.peek(si.symbols["patterns"], len(pattern)) == pattern, "Stored profile")
    colors = bytes(range(30))
    arm.cpu.mem_write(PACKET, colors)
    require(call("upload_colors", PACKET, len(colors)) == 1, "Colour chunks")
    require(si.cpu.peek(CONTROLLER + 1928, 30) == colors, "Strip data")
    expected = bytes(0xFC if b == "1" else 0xC0 for x in colors for b in f"{x:08b}")
    require(si.waveform == expected + b"\0", "SPI2 waveform")

    # Follow the comparator into byte six of the report Main receives.
    def check_link(expected):
        require(call("board_exchange", 0, BUFFER, 0) == 1, "Cable poll")
        require(arm.cpu.mem_read(BUFFER + 6, 1)[0] == expected, "Cable state")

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
    check_link(1)
    si.write(CONTROLLER + 224, "B", 1)
    check_link(2)
    si.write(CONTROLLER + 224, "B", 0)
    si.write(CONTROLLER + 328, "I", 0)
    si.p33.regs[LVCMP] = 0
    si.call("charger_input_wake")
    si.poll()
    check_link(0)

    seen = [request[2] for request in si.requests]
    require(len(seen) == 21 and si.polls == 7, "Unexpected transfer count")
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
