"""BR23 loader, clock tree and interrupt table at the first input service."""

from struct import pack_into, unpack_from

from elftools.elf.constants import SH_FLAGS
from elftools.elf.elffile import ELFFile

from addresses import FACTORY_NAMES, at, reference_image
from context import RATE, TIMER
from machine import (DATA, DATA_SIZE, FLASH, IRQ_CONTROL, MEMCMP, MEMCPY, MEMSET,
                     STRCMP, STRLEN, VECTORS, require)
from memory import PAGE
from test_diff_adc import TIMER3
from timers import TIMER1
from tools.relocations import ABS32

# The four USB DMA buffers follow the BSS clear and survive reset.
USB_BYTES = 68 + 272 + 68 + 66
UNUSED = 0x5A5A5A5A

# In the 3.6.0.5 SDFILE directory the first byte mapped at SDFILE_ROOT
# is at NOR offset APP_OFFSET. The program immediately precedes cfg_tool.bin.
SDFILE_ROOT = 0x1E00000
APP_OFFSET, CONFIG_SIZE, PROTECTED_END = 0x3000, 0x370, 0x39000


def check_geometry(symbols, length, *, development=False):
    """Check the load addresses and return those of the RAM image and its size."""
    require(symbols["__relocate_cfg"] == development, "Unexpected cfg_tool.bin relocation mode")
    require(symbols["__ram_start"] == 0 and symbols["__external_size"] == 0,
            "SI loads only internal RAM at zero")
    # cfg_tool.bin follows the factory application.
    limit = (SDFILE_ROOT + PROTECTED_END - APP_OFFSET - CONFIG_SIZE if development
             else DATA + DATA_SIZE)
    require(symbols["__flash_limit"] == limit, "Flash limit before cfg_tool.bin")
    load, ram_size = symbols["__ram_load"], symbols["__ram_size"]
    require(load == symbols["__flash_end"] and load > FLASH and load % 4 == 0 and
            ram_size % 4 == 0 and load + ram_size <= limit, "BR23 RAM load")
    require(FLASH + length == symbols["__external_load"] == load + ram_size,
            "Application length")
    return load, ram_size


def check_flat(elf, symbols, image, *, development=False):
    require(elf["e_entry"] == symbols["si_reset"] == FLASH, "Image reset vector")
    load, ram_size = check_geometry(symbols, len(image), development=development)
    # The stack has 16-byte guards at either end, then the loader handoff.
    guard = (ram_size + 31) & -32
    top = guard + 16 + 2048
    handoff = top + 16
    bss = (handoff + 40 + 31) & -32
    usb = bss + symbols["__bss_size"]
    require(symbols["stack_magic"] == guard and symbols["__irq_stack_bottom"] == guard+16
            and symbols["__irq_stack_top"] == symbols["stack_magic0"] == top
            and symbols["boot_info"] == handoff, "IRQ stack and loader handoff")
    require(symbols["__bss_start"] == bss and usb % 4 == 0 and
            usb + USB_BYTES <= symbols["HEAP_BEGIN"], "BSS and USB DMA boundaries")
    require(symbols["HEAP_END"] - symbols["HEAP_BEGIN"] == 838 * PAGE and
            symbols["HEAP1_END"] - symbols["HEAP1_BEGIN"] == 103 * PAGE,
            "Low and high page pools")
    uninitialized = []
    for section in elf.iter_sections():
        if not section["sh_flags"] & SH_FLAGS.SHF_ALLOC or not section["sh_size"]:
            continue
        start = section["sh_addr"]
        end = start + section["sh_size"]
        if section["sh_type"] == "SHT_NOBITS":
            uninitialized.append((start, end, section.name))
        else:
            require(end <= ram_size or FLASH <= start < end <= load, section.name)
            offset = (load+start if end <= ram_size else start) - FLASH
            require(image[offset:offset+end-start] == section.data(), f"Flat image {section.name}")
    require(sorted(uninitialized) == [(guard, handoff+40, ".irq_stack"), (bss, usb, ".bss"),
                                      (usb, usb+USB_BYTES, ".bss.usb_dma"),
                                      (0x2C000, 0x2CC00, ".mmu_tlb")], "Uninitialized RAM")
    dma = elf.get_section_index(".bss.usb_dma")
    buffers = sorted((s["st_value"], s["st_size"], s.name)
                     for s in elf.get_section_by_name(".symtab").iter_symbols()
                     if s["st_shndx"] == dma and s["st_info"]["type"] == "STT_OBJECT")
    require(buffers == [(usb, 68, "control_dma"), (usb+68, 272, "usb_bulk"),
                        (usb+340, 68, "hid_rx"), (usb+408, 66, "usb_aux_tx")],
            "USB DMA buffers outside the BSS clear")


def compare_initial_data(stock, cpu):
    """Compare every factory RAM object, even those now in BSS or split across modules."""
    expected = bytearray(stock[DATA - FLASH:])
    factory = reference_image()
    # Relocations still use the original ELF names. Translate once, since
    # task_create is both an old name and a different current name.
    current = {old: name for name, old in FACTORY_NAMES.items()}
    require(len(current) == len(FACTORY_NAMES), "Ambiguous factory name")
    with factory.path.open("rb") as stream:
        elf = ELFFile(stream)
        symbols = elf.get_section_by_name(".symtab")
        # Only the factory's relocations name pointers. In particular, each
        # list head points to itself and the timers are now separate from runtime.
        for section in elf.iter_sections():
            if not section.name.startswith(".rela.data."):
                continue
            for entry in section.iter_relocations():
                offset = entry["r_offset"]
                symbol = symbols.get_symbol(entry["r_info_sym"])
                target = at(current.get(symbol.name, symbol.name)) + entry["r_addend"]
                require(entry["r_info_type"] == ABS32 and
                        target == symbol["st_value"] + entry["r_addend"] and
                        unpack_from("<I", expected, offset) == (target,), "Factory data pointer")
                pack_into("<I", expected, offset, cpu.at(target))
    for name, (start, length) in factory.objects.items():
        if start < DATA_SIZE:
            initial = expected[start:start+length]
            if name == "memory_init.init":
                # Soundbox reserves a word for the factory's one-byte heap flag.
                require(length == 1, "Factory heap flag")
                initial = initial.ljust(4, b"\0")
            if name != "runtime":
                require(cpu.image.objects[name][1] == len(initial), f"Size of {name}")
            require(cpu.load(at(name), len(initial)) == initial, f"{name} before startup")


def prepare_loader(cpu):
    # Both aliases of the seven mask ROM calls are the only allowed hooks.
    services = (MEMCPY, MEMCMP, MEMSET, STRCMP, STRLEN, 0x1127D4, 0x1127D8)
    require(set(cpu.hooks) == {pc+base for pc in services for base in (0, 0x2000000)},
            "Unexpected boot service")
    cpu.write(VECTORS, "64I", *([UNUSED]*64))
    cpu.store(cpu.symbols["control_dma"], b"\xa5"*USB_BYTES)


def interrupt(cpu, line):
    service = cpu.cpu.pc
    cpu.pulse(line)
    require(cpu.resume(cpu.cpu.pc, 120000, (service,)) == service, f"IRQ {line} return")


def check_board(cpu, *, usb=False):
    require(cpu.regs[0x101074] == FLASH and cpu.regs[0x101070] == cpu.symbols["__ram_load"],
            "Flash execution bounds after reset")
    vectors = [UNUSED]*64
    controls = [0]*8
    for line, priority, name in (
            (1, 2, "exception_irq_handler"), (3, 1, "tick_irq"), (5, 3, "timer_clock_irq"),
            (7, 3, "adc_timer_irq"), (9, 3, "usb0_g_isr"), (10, 1, "wake_irq"),
            (13, 3, "port_wkup_irq_fun"), (15, 3, "bus_dma_irq"), (23, 0, "adc_isr"),
            (27, 2, "classic_rx_irq"), (28, 2, "classic_clock_irq"), (34, 3, "sleep_clients_irq"),
            (35, 3, "sleep_system_irq"), (38, 2, "le_rx_irq"), (39, 2, "le_event_irq"),
            (44, 3, "led_irq"), (60, 0, "context_irq")):
        if line == 9 and not usb:
            continue
        vectors[line] = cpu.symbols[name]
        controls[line // 8] |= (2*priority+1) << (4*(line % 8))
    require(cpu.read(VECTORS, "64I") == tuple(vectors), "Installed interrupt vectors")
    require([cpu.regs[IRQ_CONTROL+4*i] for i in range(8)] == controls, "IRQ enables and priorities")
    require(cpu.cpu.get_reg("ssp") == cpu.irq_stack_top, "IRQ stack after boot")

    system = 192000000 if usb else 96000000
    require(cpu.read(RATE, "3I") == (system, system//3, 24000000), "Board clock rates")
    require(cpu.regs[TIMER] & 1 and cpu.regs[TIMER+8] == system//100, "100 Hz scheduler")
    # Both clock profiles retain Timer 1's 2 ms interval and the
    # ADC timer period programmed during board initialization.
    require(cpu.regs[TIMER1] & 0x3FFF == 0x19 and cpu.regs[TIMER1+8] == 12000, "Timer 1")
    require(cpu.regs[TIMER3] == 0x11 and cpu.regs[TIMER3+8] == 1600, "Timer 3")
