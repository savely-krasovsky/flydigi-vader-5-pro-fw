"""BR23 loader, clock tree and interrupt table at the first input service."""

from copy import deepcopy

from elftools.elf.constants import SH_FLAGS

from context import RATE, TIMER
from diff_adc import TIMER3
from machine import (DATA, DATA_SIZE, FLASH, IRQ_CONTROL, IRQ_STACK, MEMCMP, MEMCPY, MEMSET,
                     STRCMP, STRLEN, VECTORS, require)
from timers import TIMER1

# Reset clears [0x6a00, 0x119b4). The USB DMA buffers occupy the gap
# between the cleared area and the page allocator.
BSS, USB_BUFFERS, HEAP = 0x6A00, 0x119B4, 0x11B8E
INITIAL_DATA = 0x28DE
UNUSED = 0x5A5A5A5A

# In the 3.6.0.5 SDFILE directory the first byte mapped at SDFILE_ROOT
# is at NOR offset APP_OFFSET. The program immediately precedes cfg_tool.bin.
SDFILE_ROOT = 0x1E00000
APP_OFFSET, CONFIG_SIZE, PROTECTED_END = 0x3000, 0x370, 0x39000


def check_geometry(symbols, length):
    development = symbols.get("__relocate_cfg", 0)
    require(development in (0, 1), "Unexpected cfg_tool.bin relocation mode")
    stock_end = DATA + DATA_SIZE
    limit = SDFILE_ROOT + PROTECTED_END - APP_OFFSET - CONFIG_SIZE if development else stock_end
    load = symbols["__ram_load"]
    require(load == symbols["__flash_end"] and load > FLASH and load % 4 == 0 and
            symbols["__ram_size"] == DATA_SIZE and load + DATA_SIZE <= limit,
            "BR23 RAM load")
    require(FLASH + length == symbols["__external_load"] == load + DATA_SIZE,
            "Application length")
    return load


def check_flat(elf, symbols, image):
    require(elf["e_entry"] == symbols["si_reset"] == FLASH, "Image reset vector")
    load = check_geometry(symbols, len(image))
    require(symbols["__bss_start"] == BSS and symbols["__bss_size"] == USB_BUFFERS-BSS and
            symbols["__heap_start"] == HEAP, "BSS and USB DMA boundaries")
    allocator = elf.get_section_by_name(".data.allocator")
    private_start = allocator["sh_addr"] + allocator["sh_size"]
    retained = []
    for section in elf.iter_sections():
        if not section["sh_flags"] & SH_FLAGS.SHF_ALLOC or not section["sh_size"]:
            continue
        start = section["sh_addr"]
        end = start + section["sh_size"]
        if section.name in (".data.private", ".bss.private"):
            require(private_start <= start < end <= 0x6144, "Private data outside the reset gap")
        if section["sh_type"] == "SHT_NOBITS":
            if end <= DATA_SIZE or BSS <= start < end <= USB_BUFFERS:
                continue
            retained.append((start, end, section.name))
        else:
            require(end <= DATA_SIZE or FLASH <= start < end <= load, section.name)
            offset = (load+start if end <= DATA_SIZE else start) - FLASH
            require(image[offset:offset+end-start] == section.data(), f"Flat image {section.name}")
    require(sorted(retained) == [(0x61A0, 0x69E8, ".irq_stack"),
                                 (USB_BUFFERS, HEAP, ".bss.usb_dma"),
                                 (0x2C000, 0x2CC00, ".mmu_tlb")], "Objects outside reset ranges")
    dma = elf.get_section_index(".bss.usb_dma")
    buffers = sorted((s["st_value"], s["st_size"], s.name)
                     for s in elf.get_section_by_name(".symtab").iter_symbols()
                     if s["st_shndx"] == dma and s["st_info"]["type"] == "STT_OBJECT")
    require(buffers == [(USB_BUFFERS, 68, "control_dma"), (0x119F8, 272, "usb_bulk"),
                        (0x11B08, 68, "hid_rx"), (0x11B4C, 66, "usb_aux_tx")],
            "USB DMA buffers outside the BSS clear")


def compare_initial_data(stock, image, symbols, pointers):
    # All other relocated words in the initialized data are already
    # covered by boot_pointers. Include both lighting upload callbacks.
    pointers = deepcopy(pointers)
    if pointers.fields:
        pointers.bind(0x29A8, 0x1E04824, symbols["patterns_upload"])
        pointers.bind(0x29B8, 0x1E04910, symbols["led_upload"])
    original = stock[DATA - FLASH + INITIAL_DATA:]
    linked = image[symbols["__ram_load"] - FLASH + INITIAL_DATA:]
    require(pointers.expected(INITIAL_DATA, original) == linked,
            "Initialized RAM differs before startup")


def prepare_loader(cpu):
    # Both aliases of the seven mask ROM calls are the only allowed hooks.
    services = (MEMCPY, MEMCMP, MEMSET, STRCMP, STRLEN, 0x1127D4, 0x1127D8)
    require(set(cpu.hooks) == {pc+base for pc in services for base in (0, 0x2000000)},
            "Unexpected boot service")
    cpu.write(VECTORS, "64I", *([UNUSED]*64))
    cpu.store(USB_BUFFERS, b"\xa5"*(HEAP-USB_BUFFERS))


def interrupt(cpu, line):
    service = cpu.cpu.pc
    cpu.pulse(line)
    require(cpu.resume(cpu.cpu.pc, 120000, (service,)) == service, f"IRQ {line} return")


def check_board(cpu, *, usb=False):
    require(cpu.regs[0x101074] == FLASH and cpu.regs[0x101070] == cpu.symbols.get("__ram_load", DATA),
            "Flash execution bounds after reset")
    vectors = [UNUSED]*64
    controls = [0]*8
    # Line, priority, original entry and linked handler.
    for line, priority, entry, name in (
            (1, 2, 0xD4C, "fault_entry"), (3, 1, 0x1E2E96C, "tick_irq"),
            (5, 3, 0x1E0CAAC, "timer_clock_irq"), (7, 3, 0x398, "adc_timer_irq"),
            (9, 3, 0x1E0210E, "usb_irq"), (10, 1, 0x1E0CB10, "wake_irq"),
            (13, 3, 0x1E0C8D4, "bus_port_irq"), (15, 3, 0x1E046A0, "bus_dma_irq"),
            (23, 0, 0x1E0C2C6, "adc_irq"), (27, 2, 0x1E2432A, "classic_rx_irq"),
            (28, 2, 0x1E26480, "classic_clock_irq"), (34, 3, 0x1E0D938, "sleep_clients_irq"),
            (35, 3, 0x1E0D992, "sleep_system_irq"), (38, 2, 0x1E1927A, "le_rx_irq"),
            (39, 2, 0x1E18916, "le_event_irq"), (44, 3, 0x1E0492A, "led_irq"),
            (60, 0, 0xF52, "context_irq")):
        if line == 9 and not usb:
            continue
        vectors[line] = cpu.symbols[name] if cpu.symbols else entry
        controls[line // 8] |= (2*priority+1) << (4*(line % 8))
    require(cpu.read(VECTORS, "64I") == tuple(vectors), "Installed interrupt vectors")
    require([cpu.regs[IRQ_CONTROL+4*i] for i in range(8)] == controls, "IRQ enables and priorities")
    require(cpu.cpu.get_reg("ssp") == IRQ_STACK, "IRQ stack after boot")

    system = 192000000 if usb else 96000000
    require(cpu.read(RATE, "3I") == (system, system//3, 24000000), "Board clock rates")
    require(cpu.regs[TIMER] & 1 and cpu.regs[TIMER+8] == system//100, "100 Hz scheduler")
    # Both clock profiles retain Timer 1's 2 ms interval and the
    # ADC timer period programmed during board initialization.
    require(cpu.regs[TIMER1] & 0x3FFF == 0x19 and cpu.regs[TIMER1+8] == 12000, "Timer 1")
    require(cpu.regs[TIMER3] == 0x11 and cpu.regs[TIMER3+8] == 1600, "Timer 3")
