"""Boot from an erased store and restart with only the NOR contents retained."""

from board import CONTROLLER, packet
from diff_boot import BTIF, CONFIG
from diff_dongle import boot_model, compare_state
from machine import DATA, FLASH, require
from nor import BASE, LIMIT, MAPPED, VM_DATA


class FirstBoot(boot_model()):
    read_entry = None

    def launch_without_profile(self, retained):
        if retained is None:
            # Keep the SDFILE directory and remove the optional config
            # fallback and both record stores. SI formats the VM itself.
            self.store(VM_DATA, b"\xff"*8192)
            self.store(BTIF, b"\xff"*4096)
            self.store(CONFIG, b"\xff"*512)
        else:
            self.store(MAPPED, retained)
        self.unwritten = {}
        self.read_entry = self.symbols.get("records_read", 0x1E29A7E)
        self.cpu.add_breakpoint(self.read_entry)
        self.dispatch(has_trim=retained is not None, trim_address=VM_DATA+4, oscillator_saved=False)
        self.cpu.del_breakpoint(self.read_entry)
        self.read_entry = None

        # Only the JEDEC ID read repeats. On the first boot each erase
        # and page program needs a write enable and a status check.
        commands = [event[1][0][2] for event in self.events if event[0] == "SPI0"]
        expected = [0x9F]
        if retained is None:
            expected += [0x06, 0x20, 0x05] * 2 + [0x06, 0x02, 0x05] * 4
        require(commands == expected, "Unexpected boot flash commands")
        require(self.load(BTIF+10, 10) == b"\xff"*10, "Oscillator slot should remain erased")
        self.start_host(None, None)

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
            offset = 990 if key == 104 else 598
            require(dst == self.stack_top()-offset, f"Task stack buffer for record {key}")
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
        require(self.read(CONTROLLER+92, "B") == (18,), "Default Switch profile")
        # Slot one supplies both the selected peer's address and link key.
        fields = ((626, peers[38:44]), (772, peers[22:38]), (2444, peers),
                  (5368, self.unwritten[104][2:]))
        for offset, data in fields:
            where = CONTROLLER+offset
            require(self.load(where, len(data)) == data, f"Stale peer bytes at {where:#x}")


def compare_unwritten(original, rebuilt, phase):
    # These bytes become peer data. Even a saved return address moving
    # to its correct linked target changes the controller's input.
    for key, old in original.unwritten.items():
        new = rebuilt.unwritten[key]
        if old != new:
            index = next(i for i, (x, y) in enumerate(zip(old, new, strict=True)) if x != y)
            raise AssertionError(f"{phase} stack mismatch in record {key} at byte {index}")


def compare_empty(app, image, symbols, pointers):
    retained = (None, None)
    for phase in ("Cold boot", "Restart"):
        original, rebuilt = FirstBoot(app=app), FirstBoot(app=image)
        rebuilt.symbols.update(symbols)
        pair = original, rebuilt
        for cpu, flash in zip(pair, retained, strict=True):
            require(not any(FLASH <= pc < DATA for pc in cpu.hooks), "Application hook")
            cpu.launch_without_profile(flash)
            cpu.peer_bytes()
        compare_unwritten(original, rebuilt, phase)
        compare_state(original, rebuilt, pointers)
        for frame in range(4):
            request = packet(0x24, bytes((8, 3, 40, 136, 255, 1 << frame)) + bytes(18))
            require(original.transaction(request) == rebuilt.transaction(request), f"{phase} SPI")
            for _ in range(10):
                require(original.next_frame() == rebuilt.next_frame(), f"{phase} input and LEDs")
                compare_state(original, rebuilt, pointers)
        contents = tuple(cpu.load(MAPPED, LIMIT - BASE) for cpu in pair)
        require(contents[0] == contents[1], f"{phase} NOR contents")
        if retained[0] is not None:
            require(contents == retained, "Restart changed NOR contents")
        retained = contents
    print("Cold boot and restart: all four unwritten buffers match on each boot, "
          "8 SPI transfers, 80 frames, no NOR changes on restart")
