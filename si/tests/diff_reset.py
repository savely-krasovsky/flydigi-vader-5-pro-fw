"""Start at the BR23 reset vector with dirty RAM and a loader handoff."""

from collections import Counter

from elftools.elf.elffile import ELFFile

from diff_boot import BOOT, PARAMETERS
from machine import DATA, DATA_SIZE, FLASH, IRQ_STACK, RETURN, Machine, require


def load_image(cpu, elf):
    """Use the linked load addresses, including RAM code and initialized data."""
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
                require(load == DATA+start and start+size <= DATA_SIZE, "RAM load address")
                cpu.store(load, segment.data())
    require(cpu.load(DATA, DATA_SIZE) == cpu.load(0, DATA_SIZE), "Incomplete RAM image")


def reset(cpu, target):
    core = cpu.cpu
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
    require(cpu.load(0, DATA_SIZE) == cpu.load(DATA, DATA_SIZE), "RAM copy")
    require(cpu.load(DATA_SIZE, 4) == b"\x5a"*4, "RAM overrun")
    require(cpu.load(bss-4, end-bss+8) == b"\xa5"*4 + bytes(end-bss) + b"\xa5"*4, "BSS")
    require(cpu.load(0x2CC00, 4) == b"test", "Empty extra BSS")
    require(core.get_reg("icfg") == 0, "Interrupt mask")
    require(core.get_reg("sp") == core.get_reg("ssp") == IRQ_STACK, "System stack")


def compare(elf, app):
    factory, rebuilt = Machine(app=app), Machine(elf=elf)
    load_image(rebuilt, elf)
    for cpu, target in ((factory, 0x1E2BC8A), (rebuilt, rebuilt.symbols["kernel_start"])):
        image = PARAMETERS+32
        cpu.write(image+8, "IBB", 0x6000, 3, 2)
        cpu.write(PARAMETERS, "IIIHH8s", image, 0xC0000, 0x1FC0000, 0x1234, 0x3210, b"abcdefgh")
        reset(cpu, target)
        require(cpu.read(BOOT+16, "IIIHH8s") == (0xC0000, 0x1FC0000, 0x6000, 0x1234, 0x3210,
                                                 b"abcdefgh"), "Loader parameters")
        require(cpu.read(BOOT, "B") == (2,), "VM alignment")
    require(factory.load(BOOT, 40) == rebuilt.load(BOOT, 40), "Handoff")
    return Counter(reset=1), factory.coverage()
