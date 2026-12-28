"""Start at the BR23 reset vector with dirty RAM and a loader handoff."""

from collections import Counter

from elftools.elf.constants import SH_FLAGS
from elftools.elf.elffile import ELFFile

from addresses import at, size
from flash import DIVIDER
from machine import DATA_SIZE, FLASH, IRQ_STACK, RETURN, Machine, require
from memory import MMU, Memory
from test_diff_boot import BOOT, PARAMETERS

# The mask ROM reads its boot port and oscillator here after a restart.
HANDOFF = 0x2BEDC


def copied_zeros(image):
    # The SDK sections can contain padding between objects. Count only
    # named storage there, plus the radio slots filled by the image builder.
    initialized = set()
    for index, section in enumerate(image.iter_sections()):
        if not section["sh_flags"] & SH_FLAGS.SHF_ALLOC:
            continue
        if section.name in (".os_data", ".ble_ll_data", ".classic_lmp_data", ".classic_rf_data"):
            initialized.add(index)
        if section["sh_type"] != "SHT_NOBITS":
            continue
        start, size = section["sh_addr"], section["sh_size"]
        if size and start < DATA_SIZE:
            require(start + size <= DATA_SIZE, f"{section.name} crosses the RAM image end")
            yield section.name, start, size
    for symbol in image.get_section_by_name(".symtab").iter_symbols():
        if symbol["st_info"]["type"] == "STT_OBJECT" and symbol["st_shndx"] in initialized:
            start, size = symbol["st_value"], symbol["st_size"]
            require(start + size <= DATA_SIZE, f"{symbol.name} crosses the RAM image end")
            yield symbol.name, start, size


def load_image(cpu, elf):
    """Use the linked load addresses, including RAM code and initialized data."""
    source = cpu.symbols["__ram_load"]
    with open(elf, "rb") as stream:
        image = ELFFile(stream)
        require(image.header["e_entry"] == FLASH, "Reset entry")
        for segment in image.iter_segments(type="PT_LOAD"):
            start, load, size = (segment[key] for key in ("p_vaddr", "p_paddr", "p_filesz"))
            if not size:
                continue
            if start >= FLASH:
                require(load == start, "Flash load address")
            elif start < DATA_SIZE:
                require(load == source+start and start+size <= DATA_SIZE, "RAM load address")
                cpu.store(load, segment.data())
    require(cpu.load(source, DATA_SIZE) == cpu.load(0, DATA_SIZE), "Incomplete RAM image")


def reset(cpu, target):
    core = cpu.cpu
    # The bounds are a claim about the layout, so they stay numbers.
    bss, end = 0x6A00, 0x119B4
    cpu.store(0, b"\x5a"*(DATA_SIZE+4))
    cpu.store(bss-4, b"\xa5"*(end-bss+8))
    cpu.store(0x2CC00, b"test")
    core.set_reg("icfg", 0x300)
    core.set_reg("sp", cpu.call_stack)
    core.set_reg("rets", RETURN)
    core.set_reg(0, PARAMETERS)
    core.add_breakpoint(target)
    core.pc = FLASH
    cpu.terminated = False
    require(cpu.resume(FLASH, 250000, (target,)) == target, "Reset handoff")
    source = cpu.symbols["__ram_load"]
    require(cpu.load(0, DATA_SIZE) == cpu.load(source, DATA_SIZE), "RAM copy")
    require(cpu.load(DATA_SIZE, 4) == b"\x5a"*4, "RAM overrun")
    require(cpu.load(bss-4, end-bss+8) == b"\xa5"*4 + bytes(end-bss) + b"\xa5"*4, "BSS")
    require(cpu.load(0x2CC00, 4) == b"test", "Empty extra BSS")
    require(core.get_reg("icfg") == 0, "Interrupt mask")
    require(core.get_reg("sp") == core.get_reg("ssp") == IRQ_STACK, "System stack")


def test_reset(elf, app):
    factory, rebuilt = Machine(app=app), Machine(elf=elf)
    load_image(rebuilt, elf)
    for cpu in (factory, rebuilt):
        image = PARAMETERS+32
        cpu.write(image+8, "IBB", 0x6000, 3, 2)
        cpu.write(PARAMETERS, "IIIHH8s", image, 0xC0000, 0x1FC0000, 0x1234, 0x3210, b"abcdefgh")
        reset(cpu, cpu.symbols["kernel_start"])
        require(cpu.read(at("boot_info", "map"), "IIIHH8s") ==
                (0xC0000, 0x1FC0000, 0x6000, 0x1234, 0x3210, b"abcdefgh"), "Loader parameters")
        require(cpu.read(BOOT, "B") == (2,), "VM alignment")
    require(factory.load(BOOT, size("BootInfo")) == rebuilt.load(BOOT, size("BootInfo")),
            "Handoff")
    with open(elf, "rb") as stream:
        for name, start, length in copied_zeros(ELFFile(stream)):
            require(factory.load(start, length) == rebuilt.load(start, length) == bytes(length),
                    f"{name} after reset")
    return Counter(reset=1), factory.coverage()


def test_rom(elf, app):
    target = 0x111F94
    factory, rebuilt = Memory(app=app), Memory(elf=elf)
    for cpu in (factory, rebuilt):
        core = cpu.cpu
        for index in range(16):
            core.set_reg(index, 0x55550000 + index)
        for reg in ("retx", "rete", "rets", "reti"):
            core.set_reg(reg, RETURN)
        core.set_reg("sp", IRQ_STACK)
        core.set_reg("icfg", 0)
        cpu.regs.update({MMU: 0x101, DIVIDER: 0xDEADBEEF})
        cpu.hook(0x1127D4, lambda mode, *_: cpu.events.append(("suspend", mode)))
        regions = ((at("__rom_stacks"), 2048), (at("baseband", "timers[1]"), 228))
        for base, length in regions:
            cpu.store(base-4, b"\x5a"*(length+8))
        cpu.store(HANDOFF, b"\x5a"*12)
        core.add_breakpoint(target)
        core.pc = cpu.symbols["rom_restart"]
        cpu.terminated = False
        require(cpu.resume(core.pc, 20000, (target,)) == target, "ROM handoff")
        require(cpu.writes == [(MMU, 0x100), (DIVIDER, 0xDEADBEEF & ~0x700 | 0x300)],
                "Disable MMU and set ROM divider")
        require(cpu.events == [("suspend", 0)], "Suspend flash")
        for base, length in regions:
            require(cpu.load(base-4, length+8) == b"\x5a"*4 + bytes(length) + b"\x5a"*4,
                    "ROM stacks and workspace")
        require(cpu.read(HANDOFF, "HBBII") == (0x5A5A, 12, 0x5A, 24000000, 0x5A5A5A5A),
                "Boot port and oscillator")
        require(core.get_reg("ssp") == core.get_reg("sp") == cpu.symbols["__rom_ssp"] and
                core.get_reg("usp") == cpu.symbols["__rom_usp"] and
                core.get_reg("reti") == target, "ROM stack")
        for reg in (*range(16), "psr", "rete", "retx", "rets"):
            require(not core.get_reg(reg), f"ROM register {reg}")
    return Counter(rom_restart=1), factory.coverage()
