"""Run SI from board identification through scheduled gamepad frames."""

import itertools
import random
from binascii import crc_hqx
from collections import Counter

from addresses import at, field, size
from baseband import moved_pool_headers
from board import CONTROLLER, controller, packet
from board_io import WAKE_SAMPLES
from bus import DMA_IRQ, PORT_IRQ, REGISTERS, Bus
from dongle_start import run_stage
from files import entry
from kernel import RUNNING
from loop_io import FrameLoop
from machine import IDLE, VECTORS, require
from nor import VM_DATA
from pointers import PointerBindings, moved_pointers
from records import PartialRecords
from sd_boot import BTIF
from test_diff_application import ACTIVE, AppBoot
from test_diff_board_start import compare_io
from test_diff_discovery import DiscoveryPort
from test_diff_le import variables
from test_diff_memory import MemoryPair
from test_diff_radio_measure import RX, TX, MeasurementHardware
from test_diff_radio_pll import TRIM, RadioHardware
from test_diff_reset import load_image
from usb import CONTROL, IO, check_usb_inputs

LE_ADDRESS = at("le_info", "public_address")
PEERS = controller("peers")
PEER_ADDRESS = controller("peer_address")
# Variables that the tests fill and compare next to the Controller.
GLOBALS = "runtime", "sniff_window", "board"


class Dongle(Bus):
    def record_read(self, key, dst, size, unused):
        if key == 116:
            # The peer table goes to the same buffer. A short read leaves the
            # last peer there and, after it, whatever the stack had before.
            self.store(dst + size, bytes(range(88 - size)))
        if key == 119:
            self.peers = dst
        length = PartialRecords.read_record(self, key, dst, size, unused)
        on_stack = self.cpu.get_reg("sp") <= dst < self.call_stack
        self.events[-1] = key, "stack" if on_stack else self.origin(dst), size
        return length

    def copy(self, dst, src, length, unused):
        # The source of the LE address differs. Compare the bytes copied
        # before the two trailing octets change, then the public address.
        for name in ("local_address", "product", "advertisement", "le_address", "public"):
            target = LE_ADDRESS if name == "public" else controller(name)
            if dst == self.at(target):
                if name == "advertisement":
                    require(self.read(controller("name_size"), "B") == (length,),
                            "Publish name length before copying the scan response")
                self.events.append(("identify", name, self.load(src, length)))
                break
        first, current = self.at(PEERS), self.at(PEER_ADDRESS)
        last = first + size("Controller.peers")
        if first <= dst < last:
            # The slots are copied in order, one by one or all together.
            require(dst-first == src-self.peers, "Peer slot")
            if self.events[-1][0] == "slots" and self.events[-1][1] == dst-first:
                self.events[-1] = "slots", dst-first+length
            else:
                require(dst == first, "First peer slot")
                self.events.append(("slots", length))
        if dst in (current, self.at(controller("link_key"))):
            self.events.append(("peer", dst == current, length,
                                self.read(controller("alternate_peer"), "BBB"),
                                self.read(controller("mode"), "B")))
            if dst == current and first <= src < last:
                if self.change_mode:
                    self.write(controller("mode"), "B", 19)
                self.write(controller("profile_mask"), "B", 0x5A)
        return super().copy(dst, src, length, unused)

    def startup(self):
        run_stage(self, self.startup_image, "board_io_start", "os_time_dly")


def test_dongle(elf, app):
    rng = random.Random(0x1E03594)
    windows = (*variables(*GLOBALS, "tws_repeats", "tws_esco_countdown"), (CONTROLLER, 6008),
               (LE_ADDRESS, 6), (WAKE_SAMPLES, 1))
    pair = MemoryPair(elf, app, windows, Dongle)
    examples = (15, 18, 19, 20, 0, None)
    cases = itertools.product((0, 221, 222, 255), examples, (False, True))
    # Cover each remaining value in a complete profile with a valid signature.
    others = ((0, mode, False) for mode in range(256) if mode not in examples)
    for suffix, mode, wake in itertools.chain(cases, others):
        address = rng.randbytes(4) + bytes((suffix, 255-suffix))
        state = rng.randbytes(6000)
        records = {key: rng.randbytes(length) for key, length in
                   ((104, 382), (125, 16), (122, 192), (126, 52), (116, 22), (119, 88),
                    (123, 24), (118, 54), (117, 2))}
        records[120] = bytes((0x53, mode, 1, suffix)) if mode is not None else bytes(4)
        if suffix == 222:
            records[119] = records[119][:8]
            records[120] = records[120][:2]
        pins = rng.getrandbits(32)
        control = pins ^ 0xFFFFFFFF
        for cpu in pair.both:
            cpu.change_mode = suffix == 221
            cpu.records = records.copy()
            for start, length in variables(*GLOBALS):
                cpu.store(start, state[start - at("runtime"):][:length])
            cpu.store(CONTROLLER, state)
            cpu.store(at("bluetooth_settings", "address"), address)
            cpu.write(WAKE_SAMPLES, "B", 17)
            cpu.pins[0] = 0 if wake else 0x8000
            cpu.regs[IO], cpu.regs[CONTROL] = pins, control
            cpu.io.clear()
            cpu.startup()
            check_usb_inputs(cpu, pins, control, dp_pullup=False)
        pair.check("Dongle startup")
        a, b = pair.both
        require(a.events == b.events and a.io == b.io, "Read sequence, wake event and USB pads")
        copies = [event[1] for event in a.events if event[0] == "identify"]
        require(copies == ["local_address", "product", "advertisement", "le_address", "public"],
                "Classic, Serial and LE identity copy order")
        slots = [event for event in a.events if event[0] == "slots"]
        require(slots == [("slots", 88)], "Four Classic peer slots")
        if suffix == 222:
            require(a.load(controller("peers[0].link_key[8]"), 14) == records[116][8:],
                    "Short slot read retains the tail of the last peer")
        if a.change_mode and mode in (None, 15, 18):
            require(a.read(controller("profile_mask"), "B") == (3,),
                    "Mode reloaded after peer selection")
        if not a.change_mode:
            restored = mode if mode in (15, 18, 19, 20) else 18
            require(a.read(controller("mode"), "B") == (restored,),
                    f"Record 120 profile mode {mode}")
        if not a.change_mode and mode in (None, 18):
            require(a.read(controller("profile_mask"), "B") == (0x5A,),
                    "Switch leaves the live profile mask alone")
        require(a.load(LE_ADDRESS, 6) ==
                address[:4] + bytes((v+34) & 255 for v in address[4:]), "Independent address carry")
        require(a.load(controller("product"), 16) == b"\x14\x1a\x03\x1918F500-P-A\0\x02",
                "Product label includes the following ACL packet type")
        require(a.load(controller("advertisement"), 21) == b"\x14\x09Flydigi Vader 5 Pro",
                "GAP name")
        require(a.read(controller("connection_handle"), "B") == (48,),
                "HCI reset after profile restore")
        require(a.read(controller("buttons"), "I") == (0,), "Startup buttons consumed")
    return pair.results()


def test_usb_registration(elf, app):
    port = controller("usb_port")
    pair = MemoryPair(elf, app, ((port, 1),), Bus)
    for cpu in pair.both:
        def register(*args, c=cpu):
            if c.factory:
                priority, callback = args[:2]
            else:
                mask, priority, context, callback = args[:4]
                require(mask == 255 and context == 0, "USB receives every event")
            c.events.append((priority, callback, c.read(port, "B")[0]))

        cpu.write(port, "B", 1)
        cpu.hook("register_sys_event_handler", register)
        run_stage(cpu, cpu.startup_image, "os_time_dly", "controller_launch")
        require(cpu.events == [(2, cpu.symbols["usb_device_dispatch"], 1)],
                "Register USB before clearing the previous port")
        require(cpu.read(port, "B") == (0,), "Reset USB port before controller launch")
    pair.check("USB event registration")
    return pair.results()


def boot_model():
    class Boot(MeasurementHardware, FrameLoop, AppBoot, RadioHardware, DiscoveryPort):
        def stack_top(self):
            task, = self.read(RUNNING, "I")
            base, = self.read(task + field("Task.stack"), "I")
            words, = self.read(task + field("Task.stack_words"), "I")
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
            require(self.load(controller("le_peers"), 380) == records[104][2:],
                    "Persistent peer history")
            require(self.load(controller("peer_address"), 6) == records[119][38:44], "Switch peer")

        def dispatch(self, has_trim, trim_address, *, oscillator_saved):
            self.start()
            c = self.cpu
            c.del_breakpoint(c.pc)
            self.regs[0x1E5004] = 1 << 15
            for address in REGISTERS:
                self.regs.setdefault(address, 0)
            target = self.symbols["user_task"]
            c.add_breakpoint(target)
            budget = 3000000 if has_trim else 9000000
            for tick in range(8):
                if self.resume(c.pc, budget, (target,), allow_idle=True) == target:
                    break
                require(c.status == IDLE, "Expected idle before system tick")
                self.tick()
            require(c.pc == target and tick == 4, "Dispatch user task")
            current, = self.read(RUNNING, "I")
            require(self.load(current + field("Task.name"), 10) == b"user_main\0",
                    "Running user task")
            c.del_breakpoint(target)
            host = self.symbols["host_task"]
            c.add_breakpoint(host)
            require(self.resume(c.pc, 300000, (host,)) == host, "Dispatch host after user task")
            current, = self.read(RUNNING, "I")
            require(self.load(current + field("Task.name"), 8) == b"btstack\0",
                    "Running Bluetooth host")
            c.del_breakpoint(host)
            main = self.symbols["bluetooth_task"]
            c.add_breakpoint(main)
            require(self.resume(c.pc, 300000, (main,)) == main, "Host yields to Bluetooth main")
            current, = self.read(RUNNING, "I")
            require(self.load(current + field("Task.name"), 12) == b"btmainstack\0",
                    "Running Bluetooth main")
            for line, name in ((PORT_IRQ, "port_wkup_irq_fun"), (DMA_IRQ, "bus_dma_irq")):
                require(self.read(VECTORS+4*line, "I") == (self.symbols[name],), name)
            require(self.read(controller("on_select"), "I") == (self.symbols["bus_select"],),
                    "Main selection callback")
            # The measured trim in VM 93 can survive a restart while
            # the oscillator offset in the second btif slot (110) is absent.
            require(self.read(at("rf", "oscillator_offset"), "hB") ==
                    (0, oscillator_saved), "Oscillator calibration")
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
            require(self.read(controller("mapping.motion_enabled"), "B") == (1,), "Motion enabled")

        def start_host(self, mode, action):
            c = self.cpu
            c.del_breakpoint(c.pc)
            port = self.symbols["controller_receive"]
            gamepad = self.symbols["gamepad_service"]
            reply = self.symbols["transport_send"]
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
            require(self.load(current + field("Task.name"), 10) == b"user_main\0",
                    "Back to user task")
            host, = self.read(controller("host"), "I")
            if mode is None:
                require(not host and not packets, "Host opened without a startup mode")
                return packets
            # Switch reconnect waits before paging. Xbox pairing delays
            # between scan configuration commands. Both are still on step 32.
            waiting = (mode, action) in ((18, 3), (19, 1))
            require(host and self.read(host + field("HciHost.state"), "BB") ==
                    ((1, 32) if waiting else (2, 36)), "Host state")
            return packets

    return Boot


def check_peripherals(a, b):
    compare_io(a, b, "Startup peripherals")
    require(a.accesses == b.accesses and a.anchors == b.anchors, "Classic and LE radio state")
    require(a.events == b.events and a.p33.accesses == b.p33.accesses, "Power and flash")


def check_hci(trace, mode, action):
    packets = [packet for kind, packet in trace if kind == 1]
    require(len(trace) > len(packets) >= 16, "HCI commands and replies")
    require(packets[0] == b"\x03\x0c\x00", "HCI Reset")
    tail = {(19, 1): [0xC45], (19, 3): [0xC1A, 0x405]}.get((mode, action), [0xC1A])
    require([int.from_bytes(packet[:2], "little") for packet in packets[16:]]
            == ([] if mode == 20 else tail), "Mode-specific HCI commands")


def boot_pointers(symbols):
    """Check precisely the fields populated by board and stack startup."""
    pointers = PointerBindings()
    for pointer, name in (
            (controller("report"), "exchange_report"),
            (controller("receive"), "command_receive"),
            (controller("random_bytes"), "dongle_random"),
            (controller("stage"), "frame_stage"),
            (controller("on_select"), "bus_select"),
            (controller("on_input_wake"), "sub_wakeup_isr"),
            (controller("on_full_wake"), "charge_wakeup_isr"),
            (controller("radio_idle.ops"), "idle_ops"),
            (at("controller_workers", "start"), "controller_start"),
            (at("controller_workers", "stop"), "controller_stop"),
            (at("controller_workers", "wait"), "controller_wait"),
            (at("controller_workers", "wake"), "controller_wake"),
            (at("dongle_app", "name"), "dongle_name"),
            (at("dongle_app", "ops"), "dongle_ops"),
            (at("idle_app", "name"), "idle_app_name"),
            (at("idle_app", "ops"), "idle_app_ops"),
            (at("hci_transport"), "h4_controller"),
            (at("le_controller", "exchange.radios[0].callbacks"), "advertiser_callbacks")):
        original, linked = int(at(name)), symbols[name]
        if linked != original:
            pointers.bind(pointer, original, linked)
    return pointers


def state_differences(original, rebuilt, pointers):
    differences = {}
    for start, length in ((CONTROLLER, 6000), *variables(
            "mapping", "rf", "dongle_app", "idle_app", "main_rx", "main_tx",
            "classic_exchange", "le_controller",
            # The controller's workers and what the linker puts after them.
            "controller_workers", "hci_info", "advertising", "le_suggested_tx_octets",
            "le_suggested_tx_time", "le_initial_tx_octets", "le_initial_tx_time", "le_info",
            "le_current_radio", "scan_turn", "extra_window", "active_sniff_links",
            "primary_sniff", "secondary_sniff", "last_sync_handle", "lmp_calibrating",
            "lmp_update_flags", "page_request", "classic_device", "hci_transport",
            "controller_pending",
            "mailboxes", "ready_lists", "delay_bank_a", "delay_bank_b", "pending_ready",
            "terminated_tasks", "suspended_tasks", "delayed_tasks", "overflow_tasks",
            "free_list", "stacks")):
        expected = pointers.expected(start, original.load(start, length))
        actual = rebuilt.load(start, length)
        if start == at("le_controller"):
            expected = moved_pool_headers(rebuilt, expected)
        expected = moved_pointers(start, expected, actual, rebuilt.image.moved)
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
    # After the last input frame the caller still owns its stack. Use it
    # for the public mailbox API and let the scheduler run app_core.
    cpu.call_stack = cpu.cpu.get_reg("sp")
    task, = cpu.read(RUNNING, "I")
    require(cpu.load(task + field("Task.name"), 10) == b"user_main\0", "Application request owner")
    sem = cpu.call("malloc", 116)
    require(sem, "Application request storage")
    intent, args, result = sem+80, sem+96, sem+112
    cpu.call("os_sem_create", sem, 0)
    cpu.write(args, "4I", 32, intent, sem, result)
    applications = at("dongle_app"), at("idle_app")
    core = cpu.symbols["core_name"]
    idle = cpu.symbols["idle_app_name"]
    for seq, name, action, states in ((0, idle, 2, (2, 1)), (1, 0, 0xA1B2C00, (1, 5))):
        cpu.write(intent, "4I", name, action, 0, 0)
        cpu.write(result, "I", 0xFFFFFFFF)
        status = cpu.call("os_taskq_post_type", core, 0x400000 | seq, 4, args)
        require(status == 0, "Post application request")
        wait = cpu.call("os_sem_pend", sem, 200, budget=200000)
        require(wait == 0 and cpu.read(result, "I") == (0,), "Application completion")
        require(cpu.read(RUNNING, "I") == (task,), "Return to requesting task")
        require(tuple(cpu.read(app, "B")[0] for app in applications) == states,
                "Pause dongle for idle, then resume it")
        active = at("idle_app" if name else "dongle_app") + field("Application.link")
        require(cpu.read(ACTIVE, "I") == (cpu.at(active),), "Active application")
    cpu.call("free", sem)


def test_boot(elf, app):
    Boot = boot_model()
    counts, coverage = Counter(), set()
    populated = itertools.product((15, 18, 19, 20), (1, 3), (True,))
    for mode, action, calibrated in itertools.chain(populated, [(18, 3, False)]):
        a, b = Boot(app=app), Boot(elf=elf)
        load_image(b, elf)
        pointers = boot_pointers(b.symbols)
        for cpu in (a, b):
            cpu.launch(mode, action, calibrated=calibrated)
        compare_state(a, b, pointers)
        trace = a.start_host(mode, action)
        require(trace == b.start_host(mode, action), f"Host initialization {mode}/{action}")
        compare_state(a, b, pointers)
        check_hci(trace, mode, action)
        require(a.read(controller("mode"), "B") == (mode,), "Restored mode")
        for frame in range(4):
            sample = bytes((8, 3, 40, 136, 255, 1 << frame)) + bytes(18)
            request = packet(0x24, sample)
            require(a.transaction(request) == b.transaction(request), "Boot SPI transfer")
            require(a.load(controller("sample"), 24) == sample, "Main sample received")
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
