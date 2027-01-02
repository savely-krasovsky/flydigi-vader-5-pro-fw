"""Check linked SI symbols, boot registries and the flat load image."""

import pytest
from elftools.elf.elffile import ELFFile

from addresses import at, image
from factory_state import VARIABLES
from machine import FLASH, Machine, load_elf

from tools.image import assemble
from tools.relocations import LONG_JUMP_23M2, destination

# Functions in RAM that may call into flash. None of these calls is made while the
# flash cannot fetch: they start or end something, or a fault stops the system.
CALLS_FLASH = {
    "adc_timer_irq", "exception_irq_handler", "mailbox_attach", "mailbox_detach",
    "mmu_extend", "vmalloc_", "mmu_trim", "vfree_", "nor_enter", "vQueueDelete",
    "vTaskStartScheduler", "shutdown_power_off", "stack_switch", "xTaskCreate",
    "os_current_task", "prvIdleTask", "prvDeleteTCB",
    # The heap of Soundbox shares the section of its page allocator, which a
    # task switch needs in RAM. Tasks call the heap while flash fetches, and
    # pfree leaves RAM only to reset after it was given a page it never had.
    "malloc", "zalloc", "free", "sbrk", "memory_init", "pfree",
}


def test_layout_from_another_build(elf, tmp_path):
    candidate = tmp_path / "si.elf"
    candidate.write_bytes(b"different image")
    candidate.with_suffix(".layout.json").write_bytes(elf.with_suffix(".layout.json").read_bytes())
    with pytest.raises(ValueError, match="does not match"):
        _ = image(candidate).layout


def test_ram_load_address():
    segments = [(0x1012, 2, b"xy"), (0x1000, 0x1000, b"ok")]
    assert assemble(segments, 0x1000, 0x1010, 4) == b"ok" + bytes(16) + b"xy"


def test_bad_loads(subtests):
    start, end = (0x1000, 0x1000, b"ok"), (0x1012, 2, b"xy")
    for segments in ([], [start], [end], [start, start, end],
                     [start, (0x1012, 3, b"xy")], [start, (0x100f, 0x100f, b"xy"), end],
                     [start, (0x1012, 2, b"xyz")], [start, (0x1008, 0, b"x"), end]):
        with subtests.test(segments=segments), pytest.raises(ValueError):
            assemble(segments, 0x1000, 0x1010, 4)


def test_sdfile_version(si):
    symbols = si.symbols
    start = symbols["lib_version_begin"]
    assert start == symbols["__version_sdfile"]
    assert symbols["lib_version_end"] == start + 4
    assert si.read(start, "I") == (symbols["sdfile_version"],)
    for flag in (0, 1):
        assert si.call("sdfile_version", flag) == 0x020000
    flags = []
    si.observe_call(symbols["sdfile_version"], lambda flag, *_: flags.append(flag))
    assert si.call("app_version_check") == 0
    assert flags == [1]


def test_boot_registries(si):
    symbols = si.symbols
    assert symbols["app_begin"] == symbols["static_hi_timer_end"]
    assert symbols["dongle_app"] == symbols["app_begin"]
    assert symbols["idle_app"] == symbols["dongle_app"] + 32
    assert symbols["app_end"] == symbols["idle_app"] + 32
    assert symbols["heap_end"] == symbols["app_end"]
    assert symbols["device_node_end"] - symbols["device_node_begin"] == 12
    for table, *callbacks in (("early_initcall", "app_chip_set_osc_cap", "event_start", "sd_start"),
                              ("platform_initcall", "syscfg_tools_init")):
        start = symbols[table + "_begin"]
        assert symbols[table + "_end"] - start == 4 * len(callbacks)
        assert si.read(start, f"{len(callbacks)}I") == tuple(symbols[name] for name in callbacks)
    for stage, previous in (("initcall", "lib_version_end"),
                            ("late_initcall", "early_initcall_end"),
                            ("module_initcall", "platform_initcall_end")):
        assert symbols[stage + "_begin"] == symbols[previous]
        assert symbols[stage + "_end"] == symbols[stage + "_begin"]


def test_controller_registries(si):
    symbols = si.symbols
    hooks = symbols["sys_event_handler_begin"]
    assert symbols["sys_event_handler_end"] - hooks == 8
    assert si.read(hooks, "2I") == (1, symbols["key_event"])

    # Local media (ID 12) shares slot 9 with sync calls.
    start = symbols["tws_sync_channel_begin"]
    end = symbols["tws_sync_channel_end"]
    assert end - start == 10 * 28
    assert [si.read(p, "B")[0] for p in range(start, end, 28)] == [1, 2, 3, 6, 7, 8, 9, 12, 10, 13]


def test_clock_clients(si):
    symbols = si.symbols
    cursor = symbols["clock_critical_handler_begin"]
    for client in ("board_clock", "io_clock", "timer_clock", "tick"):
        assert si.read(cursor, "2I") == (symbols[client + "_stop"], symbols[client + "_restart"])
        cursor += 8
    assert cursor == symbols["clock_critical_handler_end"]


def test_ram_records_have_storage(elf, subtests):
    with elf.open("rb") as stream:
        image = ELFFile(stream)
        symbols = image.get_section_by_name(".symtab")
        for name, section, size in (
                ("stack_magic", ".irq_stack", 16), ("irq_stack", ".irq_stack", 2048),
                ("stack_magic0", ".irq_stack", 16), ("boot_info", ".irq_stack", 40),
                ("classic_exchange", ".bss", 5128), ("acl_tx_pool", ".bss", 3072),
                ("acl_rx_pool", ".bss", 12288), ("hci_controller", ".bss", 48),
                ("command_memory", ".bss", 2560), ("le_layer", ".bss", 44),
                ("le_event_memory", ".bss", 512), ("le_controller", ".bss", 0x2144),
                ("free_list", ".bss", 8), ("stacks", ".bss", 204),
                ("mmu_tlb", ".mmu_tlb", 3072)):
            with subtests.test(name=name):
                symbol, = symbols.get_symbol_by_name(name)
                assert symbol["st_info"]["type"] == "STT_OBJECT"
                assert symbol["st_size"] == size and symbol["st_value"] % 4 == 0
                owner = image.get_section(symbol["st_shndx"])
                assert owner.name == section and owner["sh_type"] == "SHT_NOBITS"
                assert owner["sh_addr"] <= symbol["st_value"]
                assert symbol["st_value"] + size <= owner["sh_addr"] + owner["sh_size"]


def test_radio_pool_offsets(si):
    base = si.at("classic_exchange")
    assert si.at("acl_tx_pool") == base + 5128 + 2048
    assert si.at("acl_rx_pool") == si.at("acl_tx_pool_end") == si.at("acl_tx_pool") + 3072
    assert si.at("acl_rx_pool_end") == si.at("acl_rx_pool") + 12288
    assert si.at("acl_rx_pool_end") - base <= 0x7fff


def test_data_guard_before_ram_code(elf):
    with elf.open("rb") as stream:
        image = ELFFile(stream)
        guard = image.get_section_by_name(".data_magic")
        assert guard["sh_type"] == "SHT_PROGBITS"
        assert (guard["sh_addr"], guard.data()) == (0, bytes(64))
        assert image.get_section_by_name(".ram_code")["sh_addr"] == 64


def test_reset_ranges(elf, subtests):
    """All ordinary data is either copied from flash or cleared by reset."""
    linked = image(elf)
    symbols = linked.symbols
    first, last = symbols["__ram_code_end"], symbols["__ram_size"]
    bss = symbols["__bss_start"]
    assert first < last <= symbols["stack_magic"] < symbols["boot_info"] < bss
    for name in ("CurrentTCB", "uxTopReadyPriority", "xTickCount", "highCurrentTCB",
                 "xIdleTaskHandle", "sniff_window", "board", "firmware_revision", "events",
                 "bluetooth_settings", "mapping", "patterns", "le_suggested_tx_octets",
                 "le_suggested_tx_time", "le_initial_tx_octets", "le_initial_tx_time",
                 "primary_sniff", "secondary_sniff"):
        with subtests.test(name=name):
            start, size = linked.objects[name]
            assert first <= start < start + size <= last
    for name in ("xDelayedTaskList1", "xDelayedTaskList2", "xPendingReadyList", "pxDelayedTaskList",
                 "page_table", "page_limit", "physics_mem"):
        with subtests.test(name=name):
            start, size = linked.objects[name]
            assert bss <= start < start + size <= bss + symbols["__bss_size"]


def test_flat_ram_trace(elf, binary):
    cpu = Machine(app=binary.read_bytes(), names=elf)
    cpu.call("vListInitialise", 0x18000)
    offset = cpu.symbols["__ram_load"] - FLASH + cpu.at("vListInitialise")
    assert offset in cpu.coverage()


def test_allocator_reset_data(elf):
    _, loaded, symbols = load_elf(elf.read_bytes())
    start = symbols["app_end"]
    assert start % 4 == 0
    fields = ("heap_end", "heap_minimum", "heap_available", "memory_init.init")
    assert [symbols[name] for name in fields] == list(range(start, start + 16, 4))
    assert (start, bytes(16)) in loaded


def test_clock_word_slots(elf, subtests):
    _, _, symbols = load_elf(elf.read_bytes())
    fields = ("pll_rate", "source_divider", "flash_divider", "system_divider",
              "peripheral_divider", "pll_source", "pll_divider", "scale_voltage",
              "clock_profile", "source_rate", "system_rate", "peripheral_rate",
              "timer_rate", "requested_rate")
    assert len({symbols[name] for name in fields}) == len(fields)
    for name in fields:
        with subtests.test(name=name):
            assert symbols[name] % 4 == 0


def test_moved_state(elf, subtests):
    """The tests find each field of the factory structs in one variable of the
    modules, which has the size of that field."""
    linked = image(elf)
    for name, variable in VARIABLES.items():
        for field, (_, size, place) in variable.fields.items():
            if place is None:
                continue
            with subtests.test(variable=name, field=field):
                symbol, path = linked.storage(*place)
                # Image keeps only unambiguous RAM objects and resolves names
                # shared by several translation units using their debug information.
                assert symbol in linked.objects
                # A function-local counter has an ELF size but no file-scope DIE.
                if not path and symbol not in linked.layout["variables"]:
                    assert linked.objects[symbol][1] == size
                    continue
                _, kind = linked.follow(linked.layout["variables"][symbol], path)
                # This table has its last slot to itself here.
                if symbol != "usb_parts":
                    assert kind[0] == size


def inline_kernel_calls(elf, names):
    """With tasks.o in the LTO link these calls have ranges but no ELF symbols."""
    for unit in elf.get_dwarf_info(relocate_dwarf_sections=False).iter_CUs():
        source = unit.get_top_DIE().attributes.get("DW_AT_name")
        if not source or not source.value.endswith((b"tasks.c", b"queue.c")):
            continue
        for die in unit.iter_DIEs():
            if die.tag != "DW_TAG_inlined_subroutine":
                continue
            origin = die.get_DIE_from_attribute("DW_AT_abstract_origin")
            name = origin.attributes["DW_AT_name"].value.decode()
            if name in names:
                start = die.attributes["DW_AT_low_pc"].value
                end = die.attributes["DW_AT_high_pc"]
                length = end.value - start if end.form == "DW_FORM_addr" else end.value
                assert length > 0, name
                yield start, length, name


def test_ram_code_stays_in_ram(elf):
    """The emulator does not see the time of a fetch from flash, or a helper that
    the compiler no longer inlines."""
    with elf.open("rb") as stream:
        elf = ELFFile(stream)
        flash = elf.get_section_by_name(".text")["sh_addr"]
        code = elf.get_section_by_name(".ram_code")
        data, base = code.data(), code["sh_addr"]
        functions = [(s["st_value"], s["st_size"], s.name)
                     for s in elf.get_section_by_name(".symtab").iter_symbols()
                     if s["st_info"]["type"] == "STT_FUNC"]
        helpers = {"vApplicationIdleHook", "vTaskMissedYield", "pvTaskIncrementMutexHeldCount"}
        functions.extend(inline_kernel_calls(elf, helpers))
        for start, length, name in functions:
            if name in helpers:
                assert base <= start and start + length <= base + len(data), name
        # The PMU bus and its IRQ masking must work with flash suspended.
        ram = {name for start, length, name in functions
               if base <= start and start + length <= base + len(data)}
        pmu = {"p33_buf", "p33_and_1byte", "p33_or_1byte", "p33_rx_1byte", "p33_tx_1byte",
               "P33_CON_SET", "p33_soft_reset", "local_irq_disable", "local_irq_enable",
               "vApplicationIdleHook", "watchdog_clear"}
        assert pmu | helpers <= ram
        # A task switch runs with interrupts disabled, and Main waits a fixed
        # time for the report of the chip-select interrupt behind it.
        switch = {"context_irq", "stack_switch", "mmu_move", "mmu_extend", "mmu_trim",
                  "pmalloc", "pfree", "pmalloc_get_unused_pages", "ucPortCountLeadingZeros",
                  "scheduler_switched"}
        assert switch <= ram, switch - ram
        callers = set()
        for record in elf.get_section_by_name(".rela.ram_code").iter_relocations():
            pc = record["r_offset"]
            kind = record["r_info_type"]
            if destination(kind, pc, data, pc - base) < flash:
                continue
            owners = {name for start, length, name in functions if start <= pc < start + length}
            # A load from a constant in flash is just as unsafe as a call into it.
            assert not pmu & owners, f"PMU reference to flash at {pc:#x} in {pmu & owners}"
            if kind == LONG_JUMP_23M2:
                callers |= owners
    assert callers
    assert not callers - CALLS_FLASH, callers - CALLS_FLASH


def test_split_state_stops_at_its_own_bounds(si):
    for name, variable in VARIABLES.items():
        with pytest.raises(ValueError, match=f"Range outside {name}"):
            si.load(at(name) - 1, 2)
        with pytest.raises(ValueError, match=f"Range outside {name}"):
            si.load(at(name) + (variable.size - 1), 2)


def test_every_moved_field_reads_back(si, subtests):
    """Fields that only the factory image has read as zeros, and no others."""
    for name, variable in VARIABLES.items():
        for label, field in variable.fields.items():
            if field.place is None:
                continue
            with subtests.test(field=label):
                address = at(name, f"{variable.member}.{label}" if variable.member else label)
                data = bytes([0xA5]) * field.size
                si.store(address, data)
                assert si.load(address, field.size) == data
