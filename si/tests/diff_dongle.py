"""Run SI from board identification through scheduled gamepad frames."""

import itertools
from binascii import crc_hqx
import random
from pathlib import Path

from board import BOARD, CONTROLLER
from board_io import WAKE_SAMPLES
from bus import Bus
from diff_memory import MemoryPair
from diff_user_config import BT
from dongle_start import run_stage
from machine import require
from ram_order import PointerBindings
from records import PartialRecords

LE_ADDRESS = 0x4E0C


class Dongle(Bus):
    def record_read(self, key, dst, size, unused):
        offsets = {104: 578, 116: 186, 119: 186, 120: 186, 123: 220, 118: 98}
        if key in offsets:
            require(dst == self.call_stack-offsets[key], f"Stack buffer for record {key}")
        return PartialRecords.read_record(self, key, dst, size, unused)

    def copy(self, dst, src, size, unused):
        first = CONTROLLER + 2444
        if first <= dst < first + 88:
            self.events.append(("slot", dst-first, src-self.call_stack, size))
        if dst in (CONTROLLER+772, CONTROLLER+626):
            self.events.append(("peer", dst-CONTROLLER, size,
                                self.read(CONTROLLER+41, "BBB"),
                                self.read(CONTROLLER+92, "B")))
            if dst == CONTROLLER+626 and first <= src < first+88:
                if self.change_mode:
                    self.write(CONTROLLER+92, "B", 19)
                self.write(CONTROLLER+43, "B", 0x5A)
        return super().copy(dst, src, size, unused)

    def startup(self):
        run_stage(self, self.startup_image, "board_io_start", "task_delay")


def compare(elf, app):
    rng = random.Random(0x1E03594)
    windows = ((BOARD, 108), (CONTROLLER-8, 6016), (LE_ADDRESS, 6), (WAKE_SAMPLES, 1))
    pair = MemoryPair(elf, app, windows, Dongle)
    examples = (15, 18, 19, 20, 0, None)
    cases = itertools.product((0, 221, 222, 255), examples, (False, True))
    # Cover each remaining value in a complete profile with a valid signature.
    others = ((0, mode, False) for mode in range(256) if mode not in examples)
    for suffix, mode, wake in itertools.chain(cases, others):
        address = rng.randbytes(4) + bytes((suffix, 255-suffix))
        state = rng.randbytes(6000)
        records = {key: rng.randbytes(size) for key, size in
                   ((104, 382), (125, 16), (122, 192), (126, 52), (116, 22), (119, 88),
                    (123, 24), (118, 54), (117, 2))}
        records[120] = bytes((0x53, mode, 1, suffix)) if mode is not None else bytes(4)
        if suffix == 222:
            records[119] = records[119][:8]
            records[120] = records[120][:2]
        pins = rng.getrandbits(32)
        for cpu in pair.both:
            cpu.change_mode = suffix == 221
            cpu.records = records.copy()
            cpu.store(BOARD, state[:108])
            cpu.store(CONTROLLER, state)
            cpu.store(BT+32, address)
            cpu.write(WAKE_SAMPLES, "B", 17)
            cpu.pins[0] = 0 if wake else 0x8000
            cpu.regs[0x1E5100] = cpu.regs[0x1E1800] = pins
            cpu.io.clear()
            cpu.startup()
        pair.check("Dongle startup")
        a, b = pair.both
        require(a.events == b.events and a.io == b.io, "Read sequence, wake event and USB pads")
        slots = [event for event in a.events if event[0] == "slot"]
        require(slots == [("slot", i, i-186, 22) for i in range(0, 88, 22)],
                "Four independent Classic peer copies")
        if suffix == 222:
            require(a.load(CONTROLLER+2452, 14) == records[116][8:],
                    "Short slot read retains the tail of the last peer")
        if a.change_mode and mode in (None, 15, 18):
            require(a.read(CONTROLLER+43, "B") == (3,), "Mode reloaded after peer selection")
        if not a.change_mode:
            restored = mode if mode in (15, 18, 19, 20) else 18
            require(a.read(CONTROLLER+92, "B") == (restored,),
                    f"Record 120 profile mode {mode}")
        if not a.change_mode and mode in (None, 18):
            require(a.read(CONTROLLER+43, "B") == (0x5A,),
                    "Switch leaves the live profile mask alone")
        require(a.load(LE_ADDRESS, 6) ==
                address[:4] + bytes((v+34) & 255 for v in address[4:]), "Independent address carry")
        require(a.load(CONTROLLER+740, 16) == b"\x14\x1a\x03\x1918F500-P-A\0\x02",
                "Product label includes the following ACL packet type")
        require(a.load(CONTROLLER+1376, 21) == b"\x14\x09Flydigi Vader 5 Pro", "GAP name")
        require(a.read(CONTROLLER+88, "B") == (48,), "HCI reset after profile restore")
        require(a.read(CONTROLLER+288, "I") == (0,), "Startup buttons consumed")
    return pair.results()


def boot_model():
    from bus import DMA_HANDLER, DMA_IRQ, PORT_HANDLER, PORT_IRQ
    from loop_io import FrameLoop
    from diff_application import AppBoot
    from diff_boot import BTIF
    from diff_radio import CONFIG as RADIO
    from diff_discovery import DiscoveryPort
    from diff_radio_measure import MeasurementHardware, TX, RX
    from diff_radio_pll import RadioHardware, TRIM
    from files import entry
    from kernel import RUNNING
    from machine import IDLE, VECTORS
    from nor import VM_DATA

    class Boot(MeasurementHardware, FrameLoop, AppBoot, RadioHardware, DiscoveryPort):
        def stack_top(self):
            task, = self.read(RUNNING, "I")
            base, = self.read(task+64, "I")
            words, = self.read(task+4, "I")
            require(base <= self.cpu.get_reg("sp") < base+4*words, "Calibration task stack")
            return base+4*words

        def tick(self):
            self.pulse(3)

        def launch(self, mode, action, *, calibrated=True):
            lengths = ((21, 32), (104, 382), (125, 16), (122, 192), (126, 52), (116, 22),
                       (119, 88), (120, 4), (123, 24), (118, 54), (117, 2))
            records = {k: bytes((k+i) & 255 for i in range(n)) for k, n in lengths}
            # Record 110 belongs to the second fixed slot in btif. A copy
            # in the VM is ignored by the firmware's storage router.
            if calibrated:
                self.store(BTIF+10, entry(110, bytes(6)))
                records[93] = bytes(20)
            records[121] = bytes((0x53, mode, 0, action))
            payload = b"".join(entry(k, data) for k, data in records.items())
            self.store(VM_DATA+4, payload)
            self.dispatch(calibrated, VM_DATA+4+len(payload), oscillator_saved=calibrated)
            require(self.load(CONTROLLER+5368, 380) == records[104][2:], "Persistent peer history")
            require(self.load(CONTROLLER+626, 6) == records[119][38:44], "Switch peer")

        def dispatch(self, has_trim, trim_address, *, oscillator_saved):
            from bus import REGISTERS
            self.start()
            c = self.cpu
            c.del_breakpoint(c.pc)
            self.regs[0x1E5004] = 1 << 15
            for address in REGISTERS:
                self.regs.setdefault(address, 0)
            target = self.symbols.get("user_task", 0x1E0A76E)
            c.add_breakpoint(target)
            budget = 3000000 if has_trim else 9000000
            for tick in range(8):
                if self.resume(c.pc, budget, (target,), allow_idle=True) == target:
                    break
                require(c.status == IDLE, "Expected idle before system tick")
                self.tick()
            require(c.pc == target and tick == 4, "Dispatch user task")
            current, = self.read(RUNNING, "I")
            require(self.load(current+8, 10) == b"user_main\0", "Running user task")
            c.del_breakpoint(target)
            host = self.symbols.get("host_task", 0x1E1311C)
            c.add_breakpoint(host)
            require(self.resume(c.pc, 300000, (host,)) == host, "Dispatch host after user task")
            current, = self.read(RUNNING, "I")
            require(self.load(current+8, 8) == b"btstack\0", "Running Bluetooth host")
            c.del_breakpoint(host)
            main = self.symbols.get("bluetooth_task", 0x1E0B4C6)
            c.add_breakpoint(main)
            require(self.resume(c.pc, 300000, (main,)) == main, "Host yields to Bluetooth main")
            current, = self.read(RUNNING, "I")
            require(self.load(current+8, 12) == b"btmainstack\0", "Running Bluetooth main")
            for line, name, pc in ((PORT_IRQ, "bus_port_irq", PORT_HANDLER),
                                   (DMA_IRQ, "bus_dma_irq", DMA_HANDLER)):
                require(self.read(VECTORS+4*line, "I") == (self.symbols.get(name, pc),), name)
            require(self.read(CONTROLLER+372, "I") == (self.symbols.get("bus_select", 0x1E0413A),),
                    "Main selection callback")
            # The measured trim in VM 93 can survive a restart while
            # the oscillator offset in the second btif slot (110) is absent.
            require(self.read(RADIO+16, "hB") == (0, oscillator_saved), "Oscillator calibration")
            if has_trim:
                require(not self.captures and not self.readings, "Unnecessary RF calibration")
            else:
                require(self.readings[TX, 0] == 920 and self.readings[RX, 0] == 1876,
                        "Scheduled radio measurement")
                require(self.captures == {0: 15, 1: 1}, "Scheduled sample DMA")
                trim = self.load(TRIM, 20)
                require(int.from_bytes(trim[:2], "little") == crc_hqx(trim[2:], 0),
                        "Measured trim checksum")
                require(self.load(trim_address, 24) == entry(93, trim),
                        "Measured trim not appended to VM")
            require(self.read(CONTROLLER+3122, "B") == (1,), "Motion enabled")

        def start_host(self, mode, action):
            c = self.cpu
            c.del_breakpoint(c.pc)
            port = self.symbols.get("controller_receive", 0x1E181D8)
            gamepad = self.symbols.get("gamepad_service", 0x1E084B8)
            reply = self.symbols.get("transport_send", 0x1E17EA4)
            c.add_breakpoint(port)
            c.add_breakpoint(reply)
            c.add_breakpoint(gamepad)
            packets = []
            ticks = 0
            # Observe the packets in flight. Run both ends of H4, including
            # the controller's command-complete events and mailbox dispatch.
            for _ in range(64):
                pc = self.resume(c.pc, 3000000, (port, reply, gamepad), allow_idle=True)
                if pc == gamepad:
                    break
                if pc in (port, reply):
                    kind, packet, length = c.r[:3]
                    require(kind == (1 if pc == port else 4) and 2 <= length <= 258, "HCI transfer")
                    packets.append((kind, self.load(packet, length)))
                else:
                    require(c.status == IDLE, "Expected idle during wireless startup")
                    self.tick()
                    ticks += 1
            require(c.pc == gamepad and ticks == 4, "First input service during wireless startup")
            current, = self.read(RUNNING, "I")
            require(self.load(current+8, 10) == b"user_main\0", "Back to user task")
            host, = self.read(CONTROLLER+508, "I")
            if mode is None:
                require(not host and not packets, "Host opened without a startup mode")
                return packets
            # Switch reconnect waits before paging. Xbox pairing delays
            # between scan configuration commands. Both are still on step 32.
            waiting = (mode, action) in ((18, 3), (19, 1))
            require(host and self.read(host+8, "BB") == ((1, 32) if waiting else (2, 36)), "Host state")
            return packets

    return Boot


def check_peripherals(a, b):
    require(a.regs == b.regs and a.io == b.io and a.cycles == b.cycles, "Startup peripherals")
    require(a.accesses == b.accesses and a.anchors == b.anchors, "Classic and LE radio state")
    require(a.events == b.events and a.p33.accesses == b.p33.accesses, "Power and flash")


def check_hci(trace, mode, action):
    packets = [packet for kind, packet in trace if kind == 1]
    require(len(trace) > len(packets) >= 16, "HCI commands and replies")
    require(packets[0] == b"\x03\x0c\x00", "HCI Reset")
    tail = {(19, 1): [0xC45], (19, 3): [0xC1A, 0x405]}.get((mode, action), [0xC1A])
    require([int.from_bytes(packet[:2], "little") for packet in packets[16:]]
            == ([] if mode == 20 else tail), "Mode-specific HCI commands")


def boot_pointers(symbols, *, relocated):
    """Check precisely the fields populated by board and stack startup."""
    pointers = PointerBindings()
    for field, original, name in (
            (CONTROLLER+260, 0x1E03F2A, "exchange_report"),
            (CONTROLLER+264, 0x1E0436E, "command_receive"),
            (CONTROLLER+268, 0x1E031B2, "mapping_validate"),
            (CONTROLLER+272, 0x1E03DBC, "dongle_random"),
            (CONTROLLER+276, 0x1E03EE6, "frame_stage"),
            (CONTROLLER+372, 0x1E0413A, "bus_select"),
            (CONTROLLER+404, 0x1E0B24C, "charger_input_wake"),
            (CONTROLLER+408, 0x1E0B26A, "charger_full_wake"),
            (CONTROLLER+1212, 0x1E144B0, "idle_ops"),
            (0x4D48, 0x1E18126, "controller_start"),
            (0x4D4C, 0x1E1812A, "controller_stop"),
            (0x4D50, 0x1E1812E, "controller_wait"),
            (0x4D54, 0x1E1813C, "controller_wake"),
            (0x4F80, 0x1E146AA, "dongle_name"),
            (0x4F90, 0x1E143DC, "dongle_ops"),
            (0x4FA0, 0x1E1639C, "idle_app_name"),
            (0x4FB0, 0x1E143E4, "idle_app_ops"),
            (0xE570, 0x1E17BE8, "h4_controller"),
            (0xF404, 0x1E1A8F0, "advertiser_callbacks")):
        linked = symbols[name]
        if not relocated:
            require(linked == original, f"Boot symbol {name} moved in the layout link")
        elif linked != original:
            pointers.bind(field, original, linked)
    return pointers


def state_differences(original, rebuilt, pointers):
    from diff_classic_start import EXCHANGE
    from diff_le import EXCHANGE as LE_EXCHANGE

    differences = {}
    for start, size in ((CONTROLLER, 6000), (0x2A35, 900), (0x493C, 1028), (0x4D40, 0x218),
                        (0x4F74, 64), (0x6A0C, 64), (0x11694, 0x1E8), (0xE570, 8),
                        (EXCHANGE, 5128), (LE_EXCHANGE, 0x2140)):
        expected = pointers.expected(start, original.load(start, size))
        actual = rebuilt.load(start, size)
        if expected != actual:
            for i, (a, b) in enumerate(zip(expected, actual, strict=True)):
                if a != b:
                    differences[start+i] = a, b
    check_peripherals(original, rebuilt)
    return differences


def compare_state(original, rebuilt, pointers):
    differences = state_differences(original, rebuilt, pointers)
    if differences:
        raise AssertionError(f"Unexpected image difference at {min(differences):#x}")


def request_idle_and_back(cpu):
    """Submit two application requests from the running user task."""
    from diff_application import ACTIVE, APPS, IDLE
    from kernel import RUNNING

    # After the last input frame the caller still owns its stack. Use it
    # for the public mailbox API and let the scheduler run app_core.
    cpu.call_stack = cpu.cpu.get_reg("sp")
    task, = cpu.read(RUNNING, "I")
    require(cpu.load(task+8, 10) == b"user_main\0", "Application request owner")
    sem = cpu.call(cpu.symbols.get("malloc", 0x1E2E53E), 116)
    require(sem, "Application request storage")
    intent, args, result = sem+80, sem+96, sem+112
    cpu.call(cpu.symbols.get("semaphore_create", 0x2424), sem, 0)
    cpu.write(args, "4I", 32, intent, sem, result)
    core = cpu.symbols.get("core_name", 0x1E1488F)
    idle = cpu.symbols.get("idle_app_name", IDLE)
    for seq, name, action, states in ((0, idle, 2, (2, 1)), (1, 0, 0xA1B2C00, (1, 5))):
        cpu.write(intent, "4I", name, action, 0, 0)
        cpu.write(result, "I", 0xFFFFFFFF)
        status = cpu.call(cpu.symbols.get("task_post", 0x259E), core, 0x400000 | seq, 4, args)
        require(status == 0, "Post application request")
        wait = cpu.call(cpu.symbols.get("semaphore_wait", 0x2442), sem, 200, budget=200000)
        require(wait == 0 and cpu.read(result, "I") == (0,), "Application completion")
        require(cpu.read(RUNNING, "I") == (task,), "Return to requesting task")
        require(tuple(cpu.read(app, "B")[0] for app in (APPS, APPS+32)) == states,
                "Pause dongle for idle, then resume it")
        require(cpu.read(ACTIVE, "I") == (APPS+(48 if name else 16),), "Active application")
    cpu.call(cpu.symbols.get("free", 0x1E2E340), sem)


def compare_boot(elf, app):
    from collections import Counter
    from board import packet
    from diff_reset import load_image

    Boot = boot_model()
    relocated = Path(elf).name == "application.elf"
    counts, coverage = Counter(), set()
    populated = itertools.product((15, 18, 19, 20), (1, 3), (True,))
    for mode, action, calibrated in itertools.chain(populated, [(18, 3, False)]):
        a, b = Boot(app=app), Boot(elf=elf)
        load_image(b, elf)
        pointers = boot_pointers(b.symbols, relocated=relocated)
        for cpu in (a, b):
            cpu.launch(mode, action, calibrated=calibrated)
        compare_state(a, b, pointers)
        trace = a.start_host(mode, action)
        require(trace == b.start_host(mode, action), f"Host initialization {mode}/{action}")
        compare_state(a, b, pointers)
        check_hci(trace, mode, action)
        require(a.read(CONTROLLER+92, "B") == (mode,), "Restored mode")
        for frame in range(4):
            sample = bytes((8, 3, 40, 136, 255, 1 << frame)) + bytes(18)
            request = packet(0x24, sample)
            require(a.transaction(request) == b.transaction(request), "Boot SPI transfer")
            require(a.load(CONTROLLER+944, 24) == sample, "Main sample received")
            for _ in range(10):
                result = a.next_frame()
                require(result == b.next_frame(), "Input service trace")
                require(sum(kind == "led" for kind, _ in result) == 1, "LED update count")
                compare_state(a, b, pointers)
                counts["boot input frames"] += 1
        require(a.switches == b.switches and a.switches >= 40, "Context switches after startup")
        if (mode, action) == (15, 1):
            for cpu in (a, b):
                request_idle_and_back(cpu)
            compare_state(a, b, pointers)
            counts["scheduled application requests"] += 2
        counts["dongle_boot" if calibrated else "boot without trims"] += 1
        coverage.update(a.coverage())
    return counts, coverage
