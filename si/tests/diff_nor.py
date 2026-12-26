"""Check the flash device API and every low-level request it issues."""

from diff_storage import StoragePair, WINDOWS
from nor import BASE, LIMIT, GEOMETRY, MAPPED, PARTITION, STATE, Nor
from storage import BUFFER


def compare(elf, app):
    pair = StoragePair(elf, app, (*WINDOWS, *GEOMETRY, (BUFFER, 1024), (MAPPED, 2048)), Nor)
    for seed in (0, 1, 0x10, 0x800, 0x8000, 0xFFFF):
        for size in (1, 2, 15, 16, 17, 255, 256, 513):
            for machine in pair.both:
                machine.store(BUFFER, bytes(range(256)) * 4)
            pair.call("flash_whiten", 0x1E0CF38, seed, BUFFER + 1, size, budget=20000)
    for machine in pair.both:
        machine.write(BUFFER, "7I", 1, PARTITION, 0, 0x4000, BASE, MAPPED, LIMIT)
    pair.call("flash_control", 0x1E0CE2C, 0x40045601, BUFFER, result=True)
    for command in (0x40045602, 0, 99, 100, 100, 101, 102, 103, 104, 202, 203, 205):
        pair.call("flash_control", 0x1E0CE2C, command, BUFFER, result=True)
    for exponent in (-16, -1, 0, 1, 3, 15, 16, 31, 32, 239):
        pair.call("flash_capacity_blocks", 0x1E0CE16, exponent & 0xFFFFFFFF, result=True)
    for density in (14, 16, 17, 19, 24, 31, 32, 255):
        for machine in pair.both:
            machine.jedec = 0xC84000 | density
            machine.write(STATE, "3I", 0, 0, 0)
        for command in (103, 103, 100):
            pair.call("flash_control", 0x1E0CE2C, command, BUFFER, result=True)
    for machine in pair.both:
        machine.write(STATE + 4, "I", LIMIT)
        machine.store(BUFFER, bytes(range(256))*4)
        machine.erase_status = 9
    for command in (200, 201, 204):
        pair.call("flash_control", 0x1E0CE2C, command, BASE + 5, result=True)
    for offset in (0, BASE - 1, BASE, BASE + 1, LIMIT - 1):
        pair.call("flash_address", 0x862, offset, result=True)
        pair.call("flash_offset", 0x9A0, MAPPED + offset - BASE, result=True)
    for length in (0, 1, 2, 4, 255, 256, 257, 600):
        for offset in (BASE, BASE+1, BASE+254, BASE+255, LIMIT-1):
            pair.call("flash_write_at", 0x1E0CFDA, BUFFER, length, offset, result=True)
            pair.call("flash_write", 0x1E0D04C, BUFFER, offset, length, result=True)
        for offset in (BASE, BASE + 254, 0x200):
            if length or offset >= BASE:
                pair.call("flash_read_at", 0x1E0CF74, BUFFER, length, offset,
                          result=True, budget=50000)
                pair.call("flash_read", 0x1E0CFCC, BUFFER, offset, length,
                          result=True, budget=50000)
    return pair.results()


def compare_cache(elf, app):
    from flash_port import ACTIVE, CLOCK, HZ, TAGS, TICKS, FlashPort
    from machine import require
    pair = StoragePair(elf, app, (*WINDOWS, *GEOMETRY, (TAGS, 2048),
                                  (CLOCK, 4), (ACTIVE, 1)), FlashPort)
    for ways in range(4):
        for machine in pair.both:
            machine.seed_cache(MAPPED >> 12)
        pair.call("flash_cache_configure", 0xB66, ways)

    for offset in (0, 1, 31, 32, 33, 4095, 4096, 4128):
        for size in (0, 1, 2, 31, 32, 33, 256, 4096):
            for machine in pair.both:
                machine.seed_cache((MAPPED >> 12) - 1)
            pair.call("nor_invalidate", 0x9BC, BASE + offset, size, budget=15000)
    for start in (0, 12000, HZ//100 - 96, HZ//100 - 64):
        for delay in (0, 1, 10, 100):
            for machine in pair.both:
                machine.regs[TICKS] = start
            pair.call("nor_delay", 0x6E0, delay, budget=15000)
            require(pair.factory.regs[TICKS] == pair.rebuilt.regs[TICKS],
                    f"Tick delay from {start} for {delay} us")
    return pair.results()


def read_transaction(mode, restart):
    """Expected bytes on the wire for a seven-byte read at 0x123456."""
    if mode > 7:
        return []
    opcode = (0x03, 0x0B, 0x3B, 0x6B, 0xBB, 0xEB, 0xBB, 0xEB)[mode]
    lanes = (1, 1, 2, 4, 2, 4, 2, 4)[mode]
    dummy = (0, 1, 2, 4, 0, 2, 0, 2)[mode]
    transfers = [(1, False, opcode)] if mode < 6 or restart else []
    address_width = 1 if mode < 4 else lanes
    transfers.extend((address_width, False, b) for b in (0x12, 0x34, 0x56))
    if mode >= 4:
        transfers.append((lanes, False, 0xA0 if mode >= 6 else 0))
    transfers.extend((lanes, True, b) for b in range(dummy + 7))
    return [("SPI0", transfers)]


def compare_port(elf, app):
    from flash_port import ACTIVE, CLOCK, READ, SFC, SPI, SpiFlash
    from machine import require

    pair = StoragePair(elf, app, (*WINDOWS, *GEOMETRY, (CLOCK, 4), (ACTIVE, 1)), SpiFlash)

    def setup(mode):
        for machine in pair.both:
            machine.cycles.clear()
            machine.regs[SFC] = 1 | (mode << 8)
            machine.responses = iter(range(256))
            machine.store(BUFFER, b"?"*64)

    def check():
        require(pair.factory.cycles == pair.rebuilt.cycles, "SPI0 register access order")

    # The BR23 delay hook stores its volatile parameter without counting
    # down. Chip select also contains the inlined store on both edges.
    setup(0)
    pair.call("nor_cache_prime", 0x9DC)
    check()
    for ticks in (0, 1, 10, 0x12345678, 0xffffffff):
        for machine in pair.both:
            machine.store(machine.call_stack-8, b"?"*8)
        pair.call("nor_select_delay", 0xB5E, ticks)
        for machine in pair.both:
            require(machine.read(machine.call_stack-8, "II") == (0x3f3f3f3f, ticks),
                    "Chip select delay slot")
    require(not pair.factory.cycles and not pair.rebuilt.cycles, "RAM hooks leave SPI idle")

    for high in (1, 2, 0xff):
        setup(0)
        for machine in pair.both:
            machine.regs[SFC] &= ~1
        for level in (0, high):
            for machine in pair.both:
                machine.write(machine.call_stack-4, "I", 0)
            pair.call("nor_select", 0x45C, level)
            for machine in pair.both:
                require(machine.read(machine.call_stack-4, "I") == (10,), "Inlined delay")
            if not level:
                pair.call("nor_send_byte", 0x492, 0x9f)
        check()
        require(pair.factory.events == [("SPI0", [(1, False, 0x9f)])], "Chip select edges")

    # The byte primitives must leave direction and width under caller control.
    for width in (0, 1, 2):
        for read in (False, True):
            setup(0)
            control = 1 | (width << 10) | (READ if read else 0)
            for machine in pair.both:
                machine.regs[SFC] &= ~1
                machine.regs[SPI] = control
                machine.responses = iter([0xA5])
                machine.selected_bytes = []
            if read:
                require(pair.call("nor_read_lane", 0x4C2, result=True) == 0xA5, "Lane byte")
            else:
                pair.call("nor_send_lane", 0x54A, 0xA5)
            check()
            for machine in pair.both:
                require(machine.selected_bytes == [(1 << width, read, 0xA5)], "Byte transfer")
                require(machine.regs[SPI] == control, "Byte transfer changed SPI mode")
                machine.selected_bytes = None

    for offset in (0, 0xff, 0x100, 0xffff, 0x10000, 0xffffff, 0xfe123456):
        setup(0)
        pair.call("nor_read", 0x7E6, BUFFER, offset, 1, result=True, budget=30000)
        check()
    for mode in range(16):
        for size in (0, 1, 2, 31, 0x10002):
            setup(mode)
            pair.call("nor_read", 0x7E6, BUFFER, 0x123456, size, result=True, budget=30000)
            check()
        setup(mode)
        pair.call("nor_read_id", 0xB04, budget=30000)
        check()

        setup(mode)
        for machine in pair.both:
            machine.regs[SFC] &= ~1
        active = pair.call("nor_exit_continuous", 0x804, result=True)
        count = {6: 2, 7: 1}.get(mode, 0)
        expected = [("SPI0", [(1, False, 0xFF)] * count)] if count else []
        require(active == bool(count) and pair.factory.events == expected,
                f"Exit continuous mode {mode}")
        check()

        for restart in (0, 1):
            setup(mode)
            for machine in pair.both:
                machine.regs[SFC] &= ~1
            status = pair.call("nor_read_data", 0x5A8, BUFFER, 0x123456, 7, restart,
                               result=True, budget=30000)
            require(status == (7 if mode < 8 else 0xFFFFFFFF), f"Read mode {mode}")
            require(pair.factory.events == read_transaction(mode, restart),
                    f"Read sequence in mode {mode}, restart={restart}")
            check()

        # The lane helpers also handle modes 8 and 9. Enter with CS asserted
        # and check each strobe, direction change and final width reset.
        lanes = (2 if mode % 2 == 0 else 4) if 2 <= mode <= 9 else 1
        for size in (0, 1, 2, 31):
            for read in (False, True):
                setup(mode)
                for machine in pair.both:
                    machine.regs[SFC] &= ~1
                    machine.regs[SPI] = 1 if read else 1 | READ
                    machine.selected_bytes = []
                function = ("nor_receive_lanes", 0x4D6) if read else ("nor_send_lanes", 0x554)
                status = pair.call(*function, BUFFER, size, result=True)
                require(status == 0, f"Lane status in mode {mode}")
                check()
                payload = bytes(range(size)) if read else b"?" * size
                for machine in pair.both:
                    require(machine.selected_bytes == [(lanes, read, b) for b in payload],
                            f"SPI0 payload in mode {mode}")
                    require(machine.regs[SPI] == (1 | READ if read else 1), "SPI0 width reset")
                    require(machine.load(BUFFER, size+1) == payload + b"?", "SPI0 buffer end")
                    machine.selected_bytes = None
    return pair.results()


def compare_program(elf, app):
    from flash_port import ACTIVE, CLOCK, SFC, SPI, TAGS, SpiFlash
    from machine import require
    pair = StoragePair(elf, app, (*WINDOWS, *GEOMETRY, (CLOCK, 4), (ACTIVE, 1),
                                  (TAGS, 2048), (MAPPED, 65536)), SpiFlash)
    for mode in (0, 3, 5, 6, 7):
        def run(name, pc, *args, result=True):
            for machine in pair.both:
                machine.seed_cache(MAPPED >> 12)
                machine.regs[SFC] = 1 | (mode << 8)
                machine.responses = iter([1, 3, 0, 0, 0, 0])
                machine.cycles.clear()
            pair.call(name, pc, *args, result=result, budget=50000)
            require(pair.factory.cycles == pair.rebuilt.cycles, "SPI0 program order")

        for machine in pair.both:
            machine.store(BUFFER, bytes(range(256)))
        for dma in (0, 1):
            for size in (0, 1, 64, 256):
                run("nor_program", 0x938, BUFFER, BASE + dma*256, size, dma)
                transfers = [(reg, value) for reg, write, value in pair.factory.cycles
                             if write and reg in (SPI + 12, SPI + 16)]
                expected = [(SPI + 12, BUFFER), (SPI + 16, size)] if dma and size else []
                require(transfers == expected, "SPI0 DMA source and count")
        for command in range(199, 206):
            for offset in (BASE + 123, LIMIT, LIMIT + 1):
                run("nor_erase", 0xA06, command, offset)
        run("nor_sleep", 0x9DE, result=False)
        run("nor_wake", 0xA92, result=False)
        pair.call("nor_enter", 0x720)
        pair.call("nor_suspend", 0xAF0)
        pair.call("nor_busy", 0xABC, result=True)
        pair.call("nor_resume", 0xADC)
        pair.call("nor_leave", 0x7CE, 0)
    return pair.results()
