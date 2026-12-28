"""Boot from an erased store and restart with only the NOR contents retained."""

from addresses import at, size as sizeof
from board import controller, packet
from boot_contract import check_board, prepare_loader
from charge_cycle import compare_charge
from files import entry
from flashplay_boot import compare_flashplay
from host_radio import Peripheral
from machine import require
from nor import BASE, LIMIT, MAPPED, VM_DATA
from power_button import compare_button
from power_cycle import ShutdownHardware
from test_diff_boot import BTIF, CONFIG
from test_diff_dongle import compare_state
from test_diff_usb_irq import UsbControl
from usb import UsbRegisters
from usb_start import compare_usb

BANK = 4096
# Mapped destinations and payload lengths. A sector erase carries no payload.
FORMAT = ((VM_DATA, 0), (VM_DATA+BANK, 0), (VM_DATA, 4))
ADDRESS = ((BTIF, 10),)
TRIM = ((VM_DATA+4, 4), (VM_DATA+8, 20))


def seed_peers(cpu, key, dst, size):
    """Fill the buffer of a peer record that is about to be read.

    Without the record the firmware keeps what the stack had here, which
    depends on the frames of each image. Records 116, 119 and 120 share one
    buffer.
    """
    if key in (104, 116):
        length = size if key == 104 else sizeof("Controller.peers")
        cpu.store(dst, bytes((key + i) % 256 for i in range(length)))


class FirstBoot(ShutdownHardware, UsbControl, UsbRegisters, Peripheral):
    read_entry = None
    checkpoints = None

    def contents(self):
        return self.load(MAPPED, LIMIT - BASE)

    def apply(self):
        super().apply()
        # The NOR model completes each program or erase at CS release.
        # Save the cold image after the following ready status read.
        if self.checkpoints is not None and self.selected_bytes[0][2] == 0x05:
            self.checkpoints.append(self.contents())

    def launch_without_profile(self, retained, writes, *, trim_address):
        if retained is None:
            # Keep the SDFILE directory and remove the optional config
            # fallback and both record stores. SI formats the VM itself.
            self.store(VM_DATA, b"\xff"*(2*BANK))
            self.store(BTIF, b"\xff"*BANK)
            self.store(CONFIG, b"\xff"*512)
        else:
            self.store(MAPPED, retained)
        prepare_loader(self)
        self.checkpoints = [self.contents()] if retained is None else None
        # Recovery can move a complete record to a new bank without measuring again.
        self.dispatch_without_peers(has_trim=trim_address is None, trim_address=trim_address)

        self.check_writes(0, writes, jedec=True)
        require(self.load(BTIF+10, 10) == b"\xff"*10, "Oscillator slot should remain erased")
        self.start_host(None, None)
        check_board(self)

    def dispatch_without_peers(self, has_trim, trim_address):
        self.unwritten = {}
        self.read_entry = self.symbols["records_read"]
        self.cpu.add_breakpoint(self.read_entry)
        self.dispatch(has_trim, trim_address, oscillator_saved=False)
        self.cpu.del_breakpoint(self.read_entry)
        self.read_entry = None

    def check_writes(self, start, writes, *, jedec=False):
        # Each write needs a write enable and a status check.
        commands = [bytes(b for _, _, b in event[1]) for event in self.events[start:]
                    if event[0] == "SPI0"]
        if jedec:
            require(commands and commands.pop(0) == b"\x9f\xc8\x40\x13", "Boot JEDEC ID")
        require(len(commands) == 3*len(writes), "Flash command count")
        for i, (address, size) in enumerate(writes):
            enable, command, status = commands[3*i:3*i+3]
            require(enable == b"\x06" and status == b"\x05\0", "Write enable and ready status")
            require(command[0] == (0x02 if size else 0x20) and len(command) == 4+size and
                    int.from_bytes(command[1:4], "big") == BASE + address - MAPPED,
                    "Flash write location and length")

    def resume(self, start, budget, stops=(), *, allow_idle=False):
        # Stop at the read boundary without replacing the function. Capture
        # the caller's buffer before the read and check it again on return.
        if self.read_entry is None:
            return super().resume(start, budget, stops, allow_idle=allow_idle)
        for _ in range(128):
            start = super().resume(start, budget, (*stops, self.read_entry), allow_idle=allow_idle)
            if start != self.read_entry:
                return start
            key, dst, size = self.cpu.r[:3]
            if key not in (104, 116, 119, 120):
                continue
            require(self.cpu.get_reg("sp") <= dst < self.stack_top(),
                    f"Task stack buffer for record {key}")
            seed_peers(self, key, dst, size)
            before = self.load(dst, size)
            ret = self.cpu.get_reg("rets")
            self.cpu.add_breakpoint(ret)
            start = super().resume(start, budget, (ret,))
            self.cpu.del_breakpoint(ret)
            require(start == ret and self.cpu.r[0] == (-249 & 0xffffffff), "Absent peer record")
            require(self.load(dst, size) == before, "Missing read changed the caller's bytes")
            self.unwritten[key] = before
        raise AssertionError("Too many storage reads during dispatch")

    def peer_bytes(self):
        require({k: len(v) for k, v in self.unwritten.items()} ==
                {104: 382, 116: 22, 119: 88, 120: 4}, "Startup peer history reads")
        peers = self.unwritten[119]
        require(self.unwritten[116] == peers[:22] and self.unwritten[120] == peers[:4],
                "Reuse of last peer and profile buffer")
        require(self.read(controller("mode"), "B") == (18,), "Default Switch profile")
        # Slot one supplies both the selected peer's address and link key.
        copies = (("peer_address", peers[38:44]), ("link_key", peers[22:38]), ("peers", peers),
                  ("le_peers", self.unwritten[104][2:]))
        for name, data in copies:
            require(self.load(controller(name), len(data)) == data, f"Stale bytes in {name}")


def exchange_banks(nor):
    i = VM_DATA - MAPPED
    return nor[:i] + nor[i+BANK:i+2*BANK] + nor[i:i+BANK] + nor[i+2*BANK:]


def compare_empty(app, image, names, pointers):
    def boot(phase, retained, writes, *, trim_address=None):
        original, rebuilt = FirstBoot(app=app), FirstBoot(app=image, names=names)
        pair = original, rebuilt
        for cpu, flash in zip(pair, retained, strict=True):
            cpu.launch_without_profile(flash, writes, trim_address=trim_address)
            cpu.peer_bytes()
        compare_state(original, rebuilt, pointers)
        require(original.contents() == rebuilt.contents(), f"{phase} NOR contents")
        return pair

    def input_frames(phase, original, rebuilt):
        for frame in range(4):
            request = packet(0x24, bytes((8, 3, 40, 136, 255, 1 << frame)) + bytes(18))
            require(original.transaction(request) == rebuilt.transaction(request), f"{phase} SPI")
            for _ in range(10):
                require(original.next_frame() == rebuilt.next_frame(), f"{phase} input and LEDs")
                compare_state(original, rebuilt, pointers)
        return original.contents(), rebuilt.contents()

    cold = boot("Cold boot", (None, None), FORMAT + ADDRESS + TRIM, trim_address=VM_DATA+4)
    saved = input_frames("Cold boot", *cold)
    require(saved[0] == saved[1], "Cold boot NOR")
    restart = boot("Restart", saved, ())
    require(input_frames("Restart", *restart) == saved, "Restart changed NOR contents")

    # The first two erases leave the blank store unchanged. At the
    # other extreme the last page program is the complete restart above.
    require(cold[0].checkpoints == cold[1].checkpoints, "Cold boot checkpoints")
    checkpoints = zip(cold[0].checkpoints, cold[1].checkpoints, strict=True)
    blank, erase_a, erase_b, marker, address, header, complete = checkpoints
    require(blank == erase_a == erase_b and complete == saved, "NOR boundaries")

    after_marker = boot("After VM marker", marker, ADDRESS + TRIM, trim_address=VM_DATA+4)
    require(after_marker[0].contents() == saved[0], "VM marker recovery")
    after_address = boot("After address", address, TRIM, trim_address=VM_DATA+4)
    require(after_address[0].contents() == saved[0], "Address recovery")

    # With only the trim header present, the VM collects into the other
    # bank. The two markers precede erasure of the source bank.
    spare = VM_DATA + BANK
    copying = ((spare, 4),)
    finish = ((spare, 4), (VM_DATA, 0), (spare, 4))
    moved = tuple((address + BANK, size) for address, size in TRIM)
    after_header = boot("After trim header", header, copying + finish + moved, trim_address=spare+4)
    require(after_header[0].contents() == exchange_banks(saved[0]), "Trim header recovery")
    compare_button(*restart, pointers)

    # Use the cold pair for a separate Main handshake. The 4-byte bank
    # marker and 24-byte trim record are the only VM data at this point.
    for cpu in cold:
        cpu.checkpoints = []
    updated = identify(cold, pointers, first=True)
    compare_flashplay(*cold, pointers)
    restored = boot("After IDENTIFY", updated, ())
    require(identify(restored, pointers, first=False) == updated, "Repeated IDENTIFY changed NOR")
    compare_usb(*restored, pointers)

    # If the model header was the last completed write, only record 93
    # has a valid body. Copy its header and payload in one page program.
    model_header, complete = zip(cold[0].checkpoints, cold[1].checkpoints, strict=True)
    require(model_header[0] == model_header[1] and complete == updated, "Model checkpoints")
    recovery = copying + ((spare+4, 24),) + finish
    recovered = boot("After model header", model_header, recovery)
    require(recovered[0].contents() == exchange_banks(saved[0]), "Retain the measured trim")
    retried = identify(recovered, pointers, first=True, bank=spare)
    require(retried[0] == exchange_banks(updated[0]), "Model retry in spare bank")
    restored = boot("After model retry", retried, ())
    require(identify(restored, pointers, first=False, bank=spare) == retried, "Model in spare bank")
    compare_charge(*restored, pointers)


def identify(pair, pointers, *, first, bank=VM_DATA):
    # Main 7.2.2.8, Vader 5 Pro and a synthetic serial with Main's fixed prefix.
    serial = bytes((0x14, 0x20)) + bytes(range(11))
    request = packet(0x23, b"\x28\x72\x82" + serial)
    reply = packet(0x23, b"\x05\x36\0")
    model = bytes(16) + b"\x82" + bytes(15)
    prior = bytes(16) + b"\x80" + bytes(15) if first else model
    address = bank + 28
    offset = address - MAPPED
    record = entry(21, model)
    old = pair[0].contents()
    expected = old[:offset] + record + old[offset+len(record):]
    for cpu in pair:
        require(cpu.read(controller("model_loaded"), "B") == (1,) and
                cpu.load(controller("identity"), 32) == prior,
                "Board startup model cache")
        require(cpu.load(controller("serial"), 13) == bytes(13), "Serial retained across reset")
        written = []
        cpu.observe_call("records_write",
                         lambda key, src, size, _, log=written: log.append((key, src, size)))
        start = len(cpu.events)
        cycles = len(cpu.cycles)
        require(cpu.transaction(request) == reply, "SI version reply")
        require(cpu.read(at("runtime", "main_version"), "H") == (0x7228,), "Main version")
        require(cpu.load(controller("serial"), 13) == serial, "Main serial")
        require(cpu.load(controller("identity"), 32) == model, "Updated model cache")
        require(written == ([(21, cpu.at(controller("identity")), 32)] if first else []),
                "Model store requests")
        cpu.check_writes(start, ((address, 4), (address+4, 32)) if first else ())
        require(first or len(cpu.cycles) == cycles, "Repeated IDENTIFY touched SPI0")
        require(cpu.contents() == expected, "Only the model record may change")
    compare_state(*pair, pointers)
    require(pair[0].next_frame() == pair[1].next_frame(), "Input after IDENTIFY")
    compare_state(*pair, pointers)
    retained = tuple(cpu.contents() for cpu in pair)
    require(retained == (expected, expected), "NOR after resuming input")
    return retained
