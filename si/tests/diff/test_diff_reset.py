"""Start at the BR23 reset vector with dirty RAM and a loader handoff."""

from collections import Counter

from elftools.elf.elffile import ELFFile

from addresses import at, size
from machine import FLASH, RETURN, Machine, require
from test_diff_boot import BOOT, PARAMETERS


def copied_zeros(image, ram_size):
    # Only the SDK keeps zeroed records in the image that reset copies.
    initialized = {image.get_section_index(name) for name in
                   (".os_data", ".ble_ll_data", ".classic_lmp_data", ".classic_rf_data")}
    for symbol in image.get_section_by_name(".symtab").iter_symbols():
        if symbol["st_info"]["type"] == "STT_OBJECT" and symbol["st_shndx"] in initialized:
            start, size = symbol["st_value"], symbol["st_size"]
            require(start + size <= ram_size, f"{symbol.name} crosses the RAM image end")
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
            elif start < cpu.ram_size:
                require(load == source+start and start+size <= cpu.ram_size, "RAM load address")
                cpu.store(load, segment.data())
    require(cpu.load(source, cpu.ram_size) == cpu.load(0, cpu.ram_size), "Incomplete RAM image")


def reset(cpu, target):
    core = cpu.cpu
    bss, end = cpu.symbols["__bss_start"], cpu.symbols["control_dma"]
    dma = cpu.symbols["usb_aux_tx"] + size("usb_aux_tx") - end
    require(bss + cpu.symbols["__bss_size"] == end, "BSS ends at USB DMA")
    cpu.store(0, b"\x5a"*bss)
    cpu.store(bss-4, b"\xa5"*(end-bss+4+dma))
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
    require(cpu.load(0, cpu.ram_size) == cpu.load(source, cpu.ram_size), "RAM copy")
    require(cpu.load(cpu.ram_size, 4) == b"\x5a"*4, "RAM overrun")
    require(cpu.load(bss-4, end-bss+4) == b"\xa5"*4 + bytes(end-bss), "BSS")
    require(cpu.load(end, dma) == b"\xa5"*dma, "USB DMA survived reset")
    require(cpu.load(0x2CC00, 4) == b"test", "Page table")
    require(core.get_reg("icfg") == 0, "Interrupt mask")
    require(core.get_reg("sp") == core.get_reg("ssp") == cpu.irq_stack_top, "System stack")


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
        for name, start, length in copied_zeros(ELFFile(stream), rebuilt.ram_size):
            require(factory.load(at(name), length) == rebuilt.load(start, length) == bytes(length),
                    f"{name} after reset")
    return Counter(reset=1), factory.coverage()
