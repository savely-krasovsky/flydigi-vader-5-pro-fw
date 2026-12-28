"""Check linked SI symbols, boot registries and the flat load image."""

import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

from elftools.elf.elffile import ELFFile
from diff_kernel import KernelPair
from diff_reset import copied_zeros
from machine import DATA_SIZE, ELF, Machine, load_elf

from tools.image import assemble
from tools.layout import (FLASH, Range, compare_body, compare_image, image_regressions,
                          linked_bodies, local_section, provider, ranges, source_ranges)


class ImageTests(unittest.TestCase):
    def test_whole_range_comparison(self):
        self.assertEqual(compare_body(True, b"abcd", b"abcd"), ("exact", 0))
        self.assertEqual(compare_body(True, b"abcX", b"abcd"), ("bytes", 1))
        self.assertEqual(compare_body(True, b"ZbcX", b"abcd"), ("bytes", 2))
        self.assertEqual(compare_body(True, b"abc", b"abcd"), ("size", None))
        self.assertEqual(compare_body(True, b"abcdx", b"abcd"), ("size", None))
        self.assertEqual(compare_body(False, b"abcd", b"abcd"), ("unplaced", None))
        self.assertEqual(compare_body(False, b"", b"abcd"), ("unplaced", None))

    def test_flat_image_includes_fill_and_ram(self):
        original = b"ab\0\0cd\0f"
        self.assertEqual(compare_image(b"abx\0cd\0f", original, 4),
                         dict(equal_bytes=7, different_bytes=1, ram_bytes=4, ram_different_bytes=0))
        self.assertEqual(compare_image(b"abx\0XdYf", original, 4),
                         dict(equal_bytes=5, different_bytes=3, ram_bytes=4, ram_different_bytes=2))
        with self.assertRaises(ValueError):
            compare_image(original[:-1], original, 4)

    def test_factory_spans_include_short_tails_and_isolate_gaps(self):
        spans = [Range(FLASH+7, FLASH+9, ".text.last", "exact"),
                 Range(FLASH+1, FLASH+4, ".text.short", "open")]
        original = b"abcdefghij"
        actual = b"AbcDEFghiJ"
        self.assertEqual(compare_body(True, actual[1:3], original[1:4]), ("size", None))
        result = compare_image(actual, original, 7, spans)
        self.assertEqual(result["different_bytes"], 5)
        self.assertEqual(result["ram_different_bytes"], 1)
        self.assertEqual(result["differences_by_section"], {".text.short": 1})
        self.assertEqual(result["differences_outside_sections"], [(0, 1), (4, 6), (9, 10)])
        with self.assertRaises(ValueError):
            compare_image(actual, original, 7, spans + spans)

    def test_every_file_byte_is_required_in_the_sdk_image(self):
        original = bytes(8)
        # A section status controls the symbol check. Even an experimental
        # open range must not disable the separate flat image comparison.
        spans = [Range(FLASH + 1, FLASH + 3, ".text.open", "open"),
                 Range(FLASH + 4, FLASH + 6, ".text.other", "exact")]
        self.assertEqual(list(image_regressions(compare_image(original, original, 5, spans))), [])
        failures = (
            ["file gap [0x0, 0x1)"],
            [".text.open"],
            [".text.open"],
            ["file gap [0x3, 0x4)"],
            [".text.other"],
            [".text.other", "RAM load image"],
            ["RAM load image", "file gap [0x6, 0x7)"],
            ["RAM load image", "file gap [0x7, 0x8)"],
        )
        for offset, expected in enumerate(failures):
            with self.subTest(offset=offset):
                changed = bytearray(original)
                changed[offset] = 1
                flat = compare_image(changed, original, 5, spans)
                self.assertEqual(list(image_regressions(flat)), expected)

    def test_all_committed_ranges_must_match(self):
        for sdk, count in ((False, 1645), (True, 1697)):
            with self.subTest(sdk=sdk):
                entries = list(ranges(sdk))
                self.assertEqual(len(entries), count)
                self.assertEqual([item.section for item in entries if item.expected != "exact"], [])

    def test_disjoint_spans_with_the_same_name(self):
        spans = [Range(FLASH+i, FLASH+i+2, ".text.f", "open") for i in (0, 3)]
        result = compare_image(b"ABcDEf", b"abcdef", 5, spans)
        self.assertEqual(result["differences_by_section"], {".text.f": 4})
        self.assertEqual(result["differences_outside_sections"], [])

    def test_ram_load_address(self):
        segments = [(0x1012, 2, b"xy"), (0x1000, 0x1000, b"ok")]
        self.assertEqual(assemble(segments, 0x1000, 0x1010, 4), b"ok" + bytes(16) + b"xy")

    def test_bad_loads(self):
        start, end = (0x1000, 0x1000, b"ok"), (0x1012, 2, b"xy")
        for segments in ([], [start], [end], [start, start, end],
                         [start, (0x1012, 3, b"xy")], [start, (0x100f, 0x100f, b"xy"), end],
                         [start, (0x1012, 2, b"xyz")], [start, (0x1008, 0, b"x"), end]):
            with self.subTest(segments=segments), self.assertRaises(ValueError):
                assemble(segments, 0x1000, 0x1010, 4)


class PlacementTests(unittest.TestCase):
    def test_pointer_checks_follow_the_link_even_after_renaming(self):
        with Path(ELF).open("rb") as stream:
            fixed = ELFFile(stream).get_section_by_name(".text.startup") is not None
        with TemporaryDirectory() as tmp:
            alias = Path(tmp) / ("application.elf" if fixed else "layout.elf")
            alias.symlink_to(Path(ELF).resolve())
            pair = KernelPair(alias, bytes(DATA_SIZE), ())
            if fixed:
                with self.assertRaisesRegex(AssertionError, "Layout pointer"):
                    pair.address(FLASH, FLASH + 4)
            else:
                self.assertEqual(pair.address(FLASH, FLASH + 4), (FLASH, FLASH + 4))

    def test_copied_zero_state_excludes_alignment_gaps(self):
        # Reset also copies the padding. Only bytes occupied by named
        # scheduler and radio objects belong to the zero-state subtotal.
        with Path(ELF).open("rb") as stream:
            image = ELFFile(stream)
            initialized = {".os_data": (0x28E4, 56), ".ble_ll_data": (0x4DF8, 12),
                           ".classic_lmp_data": (0x4EB8, 12), ".classic_rf_data": (0x4F5C, 20)}
            for name, (address, size) in initialized.items():
                section = image.get_section_by_name(name)
                self.assertEqual(section["sh_type"], "SHT_PROGBITS")
                self.assertEqual((section["sh_addr"], section.data()), (address, bytes(size)))
            sections = {i for i, section in enumerate(image.iter_sections())
                        if section["sh_addr"] < DATA_SIZE and
                        (section["sh_type"] == "SHT_NOBITS" or section.name in initialized)}
            copied = {byte for _, start, size in copied_zeros(image)
                      for byte in range(start, start + size)}
            objects = {byte for symbol in image.get_section_by_name(".symtab").iter_symbols()
                       if symbol["st_info"]["type"] == "STT_OBJECT" and symbol["st_shndx"] in sections
                       for byte in range(symbol["st_value"], symbol["st_value"] + symbol["st_size"])}
        self.assertTrue(copied.isdisjoint(range(0x4EB9, 0x4EBC)))  # Padding after the sniff count.
        self.assertEqual(len(copied), 128)
        self.assertEqual(objects, copied)

    def test_measure_symbols_inside_shared_sections(self):
        # Deliberately wrong expected spans must not choose the bytes to compare.
        names = (".text.p33_transfer", ".data.sniff_window", ".rodata.word_field",
                 ".rodata.opcode_only", ".rodata.missing")
        with Path(ELF).open("rb") as stream:
            bodies = linked_bodies(ELFFile(stream), [Range(FLASH, FLASH+1, name, "exact") for name in names])
        self.assertEqual(bodies[".text.p33_transfer"][0], 0x40)
        self.assertEqual(len(bodies[".text.p33_transfer"][1]), 24)
        self.assertEqual(bodies[".data.sniff_window"][0], 0x2990)
        self.assertEqual(len(bodies[".data.sniff_window"][1]), 10)
        self.assertEqual(bodies[".rodata.word_field"], (0x1e14572, b"2\0"))
        self.assertEqual(bodies[".rodata.opcode_only"], (0x1e14574, b"1\0"))
        self.assertNotIn(".rodata.missing", bodies)

    def test_sdfile_version(self):
        si = Machine(elf=ELF)
        symbols = si.symbols
        start = symbols["lib_version_begin"]
        if not si.relocated:
            self.assertEqual(start, symbols["file_systems_end"])
        self.assertEqual(start, symbols["__version_sdfile"])
        self.assertEqual(symbols["lib_version_end"], start + 4)
        self.assertEqual(si.read(start, "I"), (symbols["sdfile_version"],))
        for flag in (0, 1):
            self.assertEqual(si.call("sdfile_version", flag), 0x020000)
        flags = []
        si.observe_call(symbols["sdfile_version"], lambda flag, *_: flags.append(flag))
        self.assertEqual(si.call("app_version_check"), 0)
        self.assertEqual(flags, [1])

    def test_boot_registries(self):
        si = Machine(elf=ELF)
        symbols = si.symbols
        self.assertEqual(symbols["applications"], symbols["static_hi_timer_end"])
        self.assertEqual(symbols["dongle_app"], symbols["applications"])
        self.assertEqual(symbols["idle_app"], symbols["dongle_app"] + 32)
        self.assertEqual(symbols["applications_end"], symbols["idle_app"] + 32)
        self.assertEqual(symbols["memory_ready"], symbols["applications_end"])
        self.assertEqual(symbols["devices_end"] - symbols["devices"], 12)
        for table, *callbacks in (("system_services", "radio_defaults", "event_start", "sd_start"),
                                  ("storage_services", "records_start")):
            start = symbols[table]
            self.assertEqual(symbols[table + "_end"] - start, 4 * len(callbacks))
            self.assertEqual(si.read(start, f"{len(callbacks)}I"),
                             tuple(symbols[name] for name in callbacks))
        for stage, previous in (("initcall", "lib_version_end"),
                                ("late_initcall", "system_services_end"),
                                ("module_initcall", "storage_services_end")):
            self.assertEqual(symbols[stage + "_begin"], symbols[previous])
            self.assertEqual(symbols[stage + "_end"], symbols[stage + "_begin"])

    def test_controller_registries(self):
        si = Machine(elf=ELF)
        symbols = si.symbols
        hooks = symbols["event_hooks"]
        self.assertEqual(symbols["event_hooks_end"] - hooks, 8)
        self.assertEqual(si.read(hooks, "2I"), (1, symbols["key_event"]))

        # Local media (ID 12) shares slot 9 with sync calls.
        start = symbols["tws_channels"]
        end = symbols["tws_channels_end"]
        self.assertEqual(end - start, 10 * 28)
        self.assertEqual([si.read(p, "B")[0] for p in range(start, end, 28)],
                         [1, 2, 3, 6, 7, 8, 9, 12, 10, 13])

    def test_spi_overlay_and_clock_clients(self):
        si = Machine(elf=ELF)
        symbols = si.symbols
        self.assertEqual(symbols["_SPI_CODE_START"], symbols["_SPI_CODE_END"])
        cursor = symbols["_SPI_CODE_END"]
        self.assertEqual(cursor, symbols["clock_clients"])
        for client in ("board_clock", "io_clock", "timer_clock", "tick"):
            self.assertEqual(si.read(cursor, "2I"),
                             (symbols[client + "_stop"], symbols[client + "_restart"]))
            cursor += 8
        self.assertEqual(cursor, symbols["clock_clients_end"])

    def test_ram_records_have_storage(self):
        with Path(ELF).open("rb") as stream:
            image = ELFFile(stream)
            symbols = image.get_section_by_name(".symtab")
            for name, address, size in (("__irq_stack_guard", 0x61A0, 16),
                                        ("irq_stack", 0x61B0, 2048),
                                        ("__irq_stack_upper_guard", 0x69B0, 16),
                                        ("boot_info", 0x69C0, 40), ("next_mode", 0x6D38, 4),
                                        ("controller_memory", 0x7310, 6712),
                                        ("acl_tx_pool", 0xA95C, 3072), ("acl_rx_pool", 0xB55C, 12288),
                                        ("hci_controller", 0xE57C, 48), ("command_memory", 0xE5AC, 2560),
                                        ("le_layer", 0xEFAC, 44),
                                        ("le_event_memory", 0xEFD8, 512),
                                        ("le_request_rejected", 0xF1D8, 4),
                                        ("le_accept_count", 0xF1DC, 1), ("le_controller", 0xF1E0, 0x2144),
                                        ("free_list", 0x117A8, 8), ("stacks", 0x117B0, 204),
                                        ("sleep_cycles", 0x11970, 4), ("paused_count", 0x11974, 4),
                                        ("tick_paused", 0x11978, 1),
                                        ("mmu_table", 0x2C000, 3072)):
                with self.subTest(name=name):
                    symbol, = symbols.get_symbol_by_name(name)
                    self.assertEqual(symbol["st_info"]["type"], "STT_OBJECT")
                    self.assertEqual((symbol["st_value"], symbol["st_size"]), (address, size))
                    section = image.get_section(symbol["st_shndx"])
                    self.assertEqual(section["sh_type"], "SHT_NOBITS")
                    if name.endswith("_pool"):
                        end, = symbols.get_symbol_by_name(name + "_end")
                        self.assertEqual(end["st_value"], address + size)

    def test_data_guard_before_ram_code(self):
        with Path(ELF).open("rb") as stream:
            image = ELFFile(stream)
            guard = image.get_section_by_name(".data_magic")
            self.assertEqual(guard["sh_type"], "SHT_PROGBITS")
            self.assertEqual((guard["sh_addr"], guard.data()), (0, bytes(64)))
            self.assertEqual(image.get_section_by_name(".ram_code")["sh_addr"], 64)

    def test_startup_data(self):
        _, _, symbols, _ = load_elf(Path(ELF).read_bytes())
        self.assertEqual(symbols["startup"], 0x2960)
        for name, offset in (("runtime", 0), ("sniff_window", 48), ("board", 60),
                             ("firmware_revision", 108), ("events", 128),
                             ("bluetooth_settings", 164), ("mapping", 213)):
            with self.subTest(name=name):
                self.assertEqual(symbols[name], symbols["startup"] + offset)

    def test_allocator_reset_data(self):
        _, loaded, symbols, _ = load_elf(Path(ELF).read_bytes())
        start = symbols["memory_ready"]
        self.assertEqual(start, 0x4FB4)
        self.assertEqual(symbols["heap_end"], start + 4)
        self.assertEqual(symbols["heap_minimum"], start + 8)
        self.assertEqual(symbols["heap_available"], start + 12)
        self.assertIn((start, bytes(16)), loaded)

    def test_clock_word_slots(self):
        _, _, symbols, _ = load_elf(Path(ELF).read_bytes())
        fields = ("pll_rate", "source_divider", "flash_divider", "system_divider",
                  "peripheral_divider", "pll_source", "pll_divider", "scale_voltage",
                  "clock_profile", "source_rate", "system_rate", "peripheral_rate",
                  "timer_rate", "requested_rate")
        for index, name in enumerate(fields):
            with self.subTest(name=name):
                self.assertEqual(symbols[name], 0x1197C + 4 * index)

    def test_constant_catalog(self):
        _, _, symbols, _ = load_elf(Path(ELF).read_bytes())
        for table, base, size in (("catalog", 0x1E14570, 6485), ("report_catalog", 0x1E1557C, 2377)):
            start, end = symbols[table], symbols[table + "_end"]
            self.assertEqual((start, end-start), (base, size))

        # A duplicate can occupy padding without changing the total size.
        start, end = symbols["catalog"], symbols["catalog_end"]
        expected = [(item.section.removeprefix(".rodata."), item.start, item.size)
                    for item in source_ranges() if start <= item.start < end]
        with Path(ELF).open("rb") as stream:
            image = ELFFile(stream)
            catalog = image.get_section_index(".catalog")
            members = [(s.name, s["st_value"], s["st_size"])
                       for s in image.get_section_by_name(".symtab").iter_symbols()
                       if s["st_shndx"] == catalog and s["st_info"]["type"] == "STT_OBJECT"]
        self.assertCountEqual(members, expected)

    def test_flash_imports_do_not_alias_loaded_bytes(self):
        _, loaded, _, imports = load_elf(Path(ELF).read_bytes())
        for address, name in imports.items():
            with self.subTest(service=name):
                self.assertFalse(any(start < address + 2 and address < start + len(data)
                                     for start, data in loaded))


class LayoutTests(unittest.TestCase):
    def test_file_local_copies(self):
        local = ".text.list_insert_tail"
        first = local_section("out/sdk/system/buffer.o", local)
        self.assertEqual(first, local_section("system/buffer.c", local))
        self.assertNotEqual(first, local_section("bluetooth/packet_pool.c", local))

    def test_provider(self):
        # A defined function counts as source even if its address changed.
        native = Range(10, 20, ".text.work", "open")
        self.assertEqual(provider(native, {".text.work"}, False), "c")
        self.assertIsNone(provider(native, set(), False))
        irq = Range(20, 24, ".text.context_irq", "exact")
        self.assertEqual(provider(irq, {irq.section}, True), "assembly")
        reset = Range(24, 32, ".text.si_reset", "exact")
        self.assertEqual(provider(reset, {reset.section}, True), "assembly")
        for name in (".text.context_start", ".text.mmu_move", ".text.stack_switch",
                     ".text.interrupt_lock", ".text.interrupt_unlock", ".text.clock_target"):
            mixed = Range(32, 44, name, "exact")
            self.assertEqual(provider(mixed, {name}, True), "assembly")
        sdk = Range(32, 44, ".text.format", "exact", True)
        self.assertEqual(provider(sdk, {sdk.section}, True), "sdk")
        runtime = Range(80, 120, ".runtime.text.libc", "exact")
        self.assertEqual(provider(runtime, set(), True), "runtime")
        self.assertIsNone(provider(Range(44, 46, ".rodata.id", "open"), set(), True))
