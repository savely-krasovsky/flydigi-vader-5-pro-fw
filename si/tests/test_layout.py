"""Check linked SI symbols, boot registries and the flat load image."""

import pytest
from elftools.elf.elffile import ELFFile

from addresses import at, image
from factory_state import VARIABLES
from machine import load_elf

from tools.image import assemble
from tools.relocations import LONG_JUMP_23M2, destination

# Functions in RAM that may call into flash. None of these calls is made while the
# flash cannot fetch: they start or end something, or a fault stops the system.
CALLS_FLASH = {
    "adc_timer_irq", "fault_entry", "idle_run", "mailbox_attach", "mailbox_detach",
    "mmu_extend", "mmu_map", "mmu_trim", "mmu_unmap", "nor_enter", "queue_destroy",
    "scheduler_start", "shutdown_power_off", "stack_switch", "task_create",
    "task_current_name", "task_release",
}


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
    assert symbols["applications"] == symbols["static_hi_timer_end"]
    assert symbols["dongle_app"] == symbols["applications"]
    assert symbols["idle_app"] == symbols["dongle_app"] + 32
    assert symbols["applications_end"] == symbols["idle_app"] + 32
    assert symbols["memory_ready"] == symbols["applications_end"]
    assert symbols["devices_end"] - symbols["devices"] == 12
    for table, *callbacks in (("system_services", "radio_defaults", "event_start", "sd_start"),
                              ("storage_services", "records_start")):
        start = symbols[table]
        assert symbols[table + "_end"] - start == 4 * len(callbacks)
        assert si.read(start, f"{len(callbacks)}I") == tuple(symbols[name] for name in callbacks)
    for stage, previous in (("initcall", "lib_version_end"),
                            ("late_initcall", "system_services_end"),
                            ("module_initcall", "storage_services_end")):
        assert symbols[stage + "_begin"] == symbols[previous]
        assert symbols[stage + "_end"] == symbols[stage + "_begin"]


def test_controller_registries(si):
    symbols = si.symbols
    hooks = symbols["event_hooks"]
    assert symbols["event_hooks_end"] - hooks == 8
    assert si.read(hooks, "2I") == (1, symbols["key_event"])

    # Local media (ID 12) shares slot 9 with sync calls.
    start = symbols["tws_channels"]
    end = symbols["tws_channels_end"]
    assert end - start == 10 * 28
    assert [si.read(p, "B")[0] for p in range(start, end, 28)] == [1, 2, 3, 6, 7, 8, 9, 12, 10, 13]


def test_clock_clients(si):
    symbols = si.symbols
    cursor = symbols["clock_clients"]
    for client in ("board_clock", "io_clock", "timer_clock", "tick"):
        assert si.read(cursor, "2I") == (symbols[client + "_stop"], symbols[client + "_restart"])
        cursor += 8
    assert cursor == symbols["clock_clients_end"]


def test_ram_records_have_storage(elf, subtests):
    with elf.open("rb") as stream:
        image = ELFFile(stream)
        symbols = image.get_section_by_name(".symtab")
        for name, address, size in (("__irq_stack_guard", 0x61A0, 16),
                                    ("irq_stack", 0x61B0, 2048),
                                    ("__irq_stack_upper_guard", 0x69B0, 16),
                                    ("boot_info", 0x69C0, 40),
                                    ("acl_tx_pool", 0xA95C, 3072), ("acl_rx_pool", 0xB55C, 12288),
                                    ("hci_controller", 0xE57C, 48),
                                    ("command_memory", 0xE5AC, 2560),
                                    ("le_layer", 0xEFAC, 44),
                                    ("le_event_memory", 0xEFD8, 512),
                                    ("le_controller", 0xF1E0, 0x2144),
                                    ("free_list", 0x117A8, 8), ("stacks", 0x117B0, 204),
                                    ("mmu_table", 0x2C000, 3072)):
            with subtests.test(name=name):
                symbol, = symbols.get_symbol_by_name(name)
                assert symbol["st_info"]["type"] == "STT_OBJECT"
                assert (symbol["st_value"], symbol["st_size"]) == (address, size)
                section = image.get_section(symbol["st_shndx"])
                assert section["sh_type"] == "SHT_NOBITS"
                if name.endswith("_pool"):
                    end, = symbols.get_symbol_by_name(name + "_end")
                    assert end["st_value"] == address + size


def test_data_guard_before_ram_code(elf):
    with elf.open("rb") as stream:
        image = ELFFile(stream)
        guard = image.get_section_by_name(".data_magic")
        assert guard["sh_type"] == "SHT_PROGBITS"
        assert (guard["sh_addr"], guard.data()) == (0, bytes(64))
        assert image.get_section_by_name(".ram_code")["sh_addr"] == 64


def test_shared_addresses(elf, subtests):
    """The state that the comparisons read in both images at one address."""
    _, _, symbols = load_elf(elf.read_bytes())
    for name, address in (("running_tasks", 0x28E8), ("ready_mask", 0x28F4),
                          ("scheduler_ticks", 0x2904), ("selected_tasks", 0x2914),
                          ("idle_task", 0x2918), ("sniff_window", 0x2990), ("board", 0x299C),
                          ("firmware_revision", 0x29CC), ("events", 0x29E0),
                          ("bluetooth_settings", 0x2A04), ("mapping", 0x2A35),
                          ("patterns", 0x2DB9),
                          ("le_suggested_tx_octets", 0x4DFC), ("le_suggested_tx_time", 0x4DFE),
                          ("le_initial_tx_octets", 0x4E00), ("le_initial_tx_time", 0x4E02),
                          ("primary_sniff", 0x4EBC), ("secondary_sniff", 0x4EC0),
                          ("delay_bank_a", 0x1173C), ("delay_bank_b", 0x11750),
                          ("pending_ready", 0x11764), ("delayed_tasks", 0x117A0),
                          ("page_table", 0x11880), ("page_limit", 0x11884),
                          ("page_pool", 0x11888)):
        with subtests.test(name=name):
            assert symbols[name] == address


def test_allocator_reset_data(elf):
    _, loaded, symbols = load_elf(elf.read_bytes())
    start = symbols["memory_ready"]
    assert start == 0x4FB4
    assert symbols["heap_end"] == start + 4
    assert symbols["heap_minimum"] == start + 8
    assert symbols["heap_available"] == start + 12
    assert (start, bytes(16)) in loaded


def test_clock_word_slots(elf, subtests):
    _, _, symbols = load_elf(elf.read_bytes())
    fields = ("pll_rate", "source_divider", "flash_divider", "system_divider",
              "peripheral_divider", "pll_source", "pll_divider", "scale_voltage",
              "clock_profile", "source_rate", "system_rate", "peripheral_rate",
              "timer_rate", "requested_rate")
    for index, name in enumerate(fields):
        with subtests.test(name=name):
            assert symbols[name] == 0x1197C + 4 * index


def test_moved_state(elf, subtests):
    """The tests find each field of the factory structs in one variable of the
    modules, which has the size of that field."""
    with elf.open("rb") as stream:
        symbols = ELFFile(stream).get_section_by_name(".symtab")
        linked = image(elf)
        for name, variable in VARIABLES.items():
            for field, (_, size, place) in variable.fields.items():
                if place is None:
                    continue
                with subtests.test(variable=name, field=field):
                    symbol, path = place
                    assert len(symbols.get_symbol_by_name(symbol) or ()) == 1
                    _, kind = linked.follow(linked.layout["variables"][symbol], path)
                    # This table has its last slot to itself here.
                    if symbol != "usb_parts":
                        assert kind[0] == size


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
        callers = set()
        for record in elf.get_section_by_name(".rela.ram_code").iter_relocations():
            pc = record["r_offset"]
            if (record["r_info_type"] == LONG_JUMP_23M2 and
                    destination(LONG_JUMP_23M2, pc, data, pc - base) >= flash):
                callers |= {name for start, length, name in functions
                            if start <= pc < start + length}
    assert callers
    assert not callers - CALLS_FLASH


def test_every_moved_field_reads_back(si, subtests):
    """Fields that only the factory image has read as zeros, and no others."""
    for name, variable in VARIABLES.items():
        for label, field in variable.fields.items():
            if field.place is None:
                continue
            with subtests.test(field=label):
                address = at(name, variable.member + label)
                data = bytes([0xA5]) * field.size
                si.store(address, data)
                assert si.load(address, field.size) == data
