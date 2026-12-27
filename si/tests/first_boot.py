"""Compare the application and unwritten peer buffers on an empty store."""

from board import CONTROLLER, packet
from diff_boot import BTIF, CONFIG
from diff_dongle import boot_model
from machine import DATA, FLASH, require
from nor import VM_DATA


class FirstBoot(boot_model()):
    read_entry = None

    def launch_empty(self):
        # Keep the SDFILE directory and remove the optional config fallback
        # as well as both record stores. The CPU formats the VM itself.
        self.store(VM_DATA, b"\xff"*8192)
        self.store(BTIF, b"\xff"*4096)
        self.store(CONFIG, b"\xff"*512)
        self.unwritten = {}
        self.read_entry = self.symbols.get("records_read", 0x1E29A7E)
        self.cpu.add_breakpoint(self.read_entry)
        self.dispatch(False, VM_DATA+4)
        self.cpu.del_breakpoint(self.read_entry)
        self.read_entry = None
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
        copied = {}
        for offset, data in fields:
            where = CONTROLLER+offset
            require(self.load(where, len(data)) == data, f"Stale peer bytes at {where:#x}")
            copied.update(enumerate(data, where))
        return copied


def compare_empty(app, image, symbols, addresses, differences, *, relocated):
    original, rebuilt = FirstBoot(app=app), FirstBoot(app=image)
    rebuilt.symbols.update(symbols)
    for cpu in (original, rebuilt):
        require(not any(FLASH <= pc < DATA for pc in cpu.hooks), "Application hook")
        cpu.launch_empty()
    a, b = original.peer_bytes(), rebuilt.peer_bytes()
    # Only the independently linked application may have different saved
    # return addresses. The placed image must reproduce the entire buffer,
    # including the two bytes skipped when copying the LE history.
    if not relocated:
        for key, old in original.unwritten.items():
            new = rebuilt.unwritten[key]
            if old != new:
                index = next(i for i, (x, y) in enumerate(zip(old, new, strict=True)) if x != y)
                raise AssertionError(f"Empty boot stack mismatch in record {key} at byte {index}")
    expected = {pos: (value, b[pos]) for pos, value in a.items() if b[pos] != value}

    def check():
        require(differences(original, rebuilt, addresses) == expected,
                "Empty boot differences outside the observed peer bytes")

    check()
    for frame in range(4):
        request = packet(0x24, bytes((8, 3, 40, 136, 255, 1 << frame)) + bytes(18))
        require(original.transaction(request) == rebuilt.transaction(request), "First boot SPI")
        for _ in range(10):
            require(original.next_frame() == rebuilt.next_frame(), "First boot input and LEDs")
            check()
    detail = (f"{len(expected)} differing RAM bytes from unwritten peer records" if relocated
              else "all four unwritten peer buffers match")
    print(f"Empty boot: {detail}, "
          "4 SPI transfers, 40 frames, no host at first input")
