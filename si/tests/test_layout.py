"""Use symbol offsets and sizes to place complete compiler input sections."""

import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from machine import DATA_SIZE, ELF, load_elf

from tools.image import assemble
from tools.place import Input, gaps, place
from tools.layout import (FLASH, Range, compare_body, compare_image, constant_pool, image_regressions,
                          linked_bodies, local_section, module_address, provider, ranges, source_ranges)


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
        for sdk in (False, True):
            with self.subTest(sdk=sdk):
                entries = list(ranges(sdk))
                self.assertTrue(entries)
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
    def test_copied_zero_state_excludes_alignment_gaps(self):
        # Reset also copies the padding. Only bytes occupied by named
        # scheduler and radio objects belong to the zero-state subtotal.
        with Path(ELF).open("rb") as stream:
            image = ELFFile(stream)
            sections = {i: section for i, section in enumerate(image.iter_sections())
                        if section["sh_type"] == "SHT_NOBITS" and section["sh_addr"] < DATA_SIZE}
            copied = {byte for section in sections.values()
                      for byte in range(section["sh_addr"], section["sh_addr"] + section["sh_size"])}
            objects = {byte for symbol in image.get_section_by_name(".symtab").iter_symbols()
                       if symbol["st_info"]["type"] == "STT_OBJECT" and symbol["st_shndx"] in sections
                       for byte in range(symbol["st_value"], symbol["st_value"] + symbol["st_size"])}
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

    def test_boot_registries(self):
        _, _, symbols, _ = load_elf(Path(ELF).read_bytes())
        self.assertEqual(symbols["devices_end"] - symbols["devices"], 12)
        for table, size in (("early_services", 4), ("system_services", 12),
                            ("storage_services", 4)):
            self.assertEqual(symbols[table + "_end"] - symbols[table], size)
        for stage, previous in (("initcall", "early_services_end"),
                                ("late_initcall", "system_services_end"),
                                ("module_initcall", "storage_services_end")):
            self.assertEqual(symbols[stage + "_begin"], symbols[previous])
            self.assertEqual(symbols[stage + "_end"], symbols[stage + "_begin"])

    def test_empty_spi_overlay(self):
        _, _, symbols, _ = load_elf(Path(ELF).read_bytes())
        self.assertEqual(symbols["_SPI_CODE_START"], symbols["_SPI_CODE_END"])
        self.assertEqual(symbols["_SPI_CODE_END"], symbols["clock_clients"])
        self.assertEqual(symbols["clock_clients_end"] - symbols["clock_clients"], 4 * 8)

    def test_startup_data(self):
        _, _, symbols, _ = load_elf(Path(ELF).read_bytes())
        self.assertEqual(symbols["controller_memory"], 0x7310)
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

    def test_constant_catalog(self):
        _, _, symbols, _ = load_elf(Path(ELF).read_bytes())
        for table, base, size in (("catalog", 0x1E14570, 6485), ("report_catalog", 0x1E1557C, 2377)):
            start, end = symbols[table], symbols[table + "_end"]
            self.assertEqual((start, end-start), (base, size))
            for item in source_ranges():
                if start <= item.start < end:
                    name = item.section.removeprefix(".rodata.")
                    with self.subTest(table=table, name=name):
                        self.assertEqual(symbols[name], item.start)

    def test_flash_imports_do_not_alias_loaded_bytes(self):
        _, loaded, _, imports = load_elf(Path(ELF).read_bytes())
        for address, name in imports.items():
            with self.subTest(service=name):
                self.assertFalse(any(start < address + 2 and address < start + len(data)
                                     for start, data in loaded))

    def test_reserve_anchors_before_best_fit(self):
        # A short neighbour leaves space to keep the start of a long body.
        holes = list(gaps([(120, 10), (144, 2)], 100, 156))
        first = Input("first", 12, 2, ".text.first", 108)
        second = Input("second", 14, 2)
        pool = Input("pool", 4, 8)
        self.assertEqual(list(place(holes, [pool, second, first])),
                         [(108, first), (130, second), (104, pool)])
        self.assertEqual(holes, [(100, 104), (146, 156)])

    def test_long_neighbour_does_not_displace_fitting_lto_input(self):
        # The bus handler grew by two bytes. The pending test still fits.
        long = Input("bus", 122, 2, ".text.bus_select", 100, 120)
        fits = Input("pending", 24, 2, ".text.spi_pending", 220, 24)
        holes = [(100, 244), (300, 424)]
        self.assertEqual(list(place(holes, [long, fits])), [(220, fits), (300, long)])
        self.assertEqual(holes, [(100, 220), (422, 424)])

    def test_fail_closed(self):
        with self.assertRaises(ValueError):
            list(gaps([(32, 16), (46, 8)], 0, 64))
        with self.assertRaises(ValueError):
            list(place([(22, 32)], [Input("pool", 10, 4)]))


class LayoutTests(unittest.TestCase):
    def test_intact_module(self):
        slots = [(0, Range(100, 140, "body", "open"), 30), (30, Range(140, 144, "one", "open"), 4),
                 (34, Range(144, 148, "two", "open"), 4)]
        self.assertEqual(module_address(slots, 38, 2), 110)
        self.assertEqual(module_address(slots, 38, 4), 100)
        self.assertEqual(module_address(slots, 40, 2), 100)
        self.assertIsNone(module_address(slots, 50, 2))

    def test_file_local_copies(self):
        local = ".text.list_insert_tail"
        first = local_section("out/sdk/system/buffer.o", local)
        self.assertEqual(first, local_section("system/buffer.c", local))
        self.assertNotEqual(first, local_section("bluetooth/packet_pool.c", local))

    def test_provider(self):
        # A definition in the fallback section counts as source. An
        # absent function or an imported linker alias does not.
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

    def test_constant_pool_requires_complete_objects_in_link_order(self):
        first = Range(100, 116, ".rodata.notify", "open")
        second = Range(116, 132, ".rodata.write", "open")
        entries = [(16, second, 16), (0, first, 16)]
        self.assertEqual(constant_pool(entries, 32), first)
        self.assertIsNone(constant_pool(entries, 48))
        self.assertIsNone(constant_pool([(0, first, 16)], 32))
        self.assertIsNone(constant_pool([(0, second, 16), (16, first, 16)], 32))
        self.assertIsNone(constant_pool([(0, first, 12), (16, second, 16)], 32))

    def test_tie_prefers_same_size(self):
        slots = [(0, Range(100, 140, "first", "open"), 30),
                 (30, Range(140, 150, "next", "open"), 10)]
        self.assertEqual(module_address(slots, 40, 2), 110)
        # Both anchors have a length discrepancy. Keep the first.
        slots[1] = (30, slots[1][1], 8)
        self.assertEqual(module_address(slots, 38, 2), 100)
