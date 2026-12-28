"""Plan a two-pass link from section metadata, then verify whole ranges."""

import argparse
import hashlib
import json
import re
from collections import Counter, defaultdict
from dataclasses import dataclass
from pathlib import Path

from elftools.elf.constants import SH_FLAGS
from elftools.elf.elffile import ELFFile

if __package__:
    from .image import build as build_image
else:
    from image import build as build_image

FLASH = 0x1E000C0
DATA = 0x1E2F288
END = 0x1E3541C
APPLICATION_SHA = "a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c"
LAYOUT = Path("reconstruction/layout.map")
# Keep mergeable string sections together. The linker folds the file
# mode "r" into the suffix of the power client name "edr".
STRING_POOLS = {
    ".rodata.no_fields": "*/bluetooth/commands.o(.rodata.str1.1) */system/diagnostic.o(.rodata.str1.1)",
    ".rodata.classic_names": "*/bluetooth/classic_sleep.o(.rodata.str1.1) */storage/address.o(.rodata.str1.1)",
}
# Anchor a complete RAM section at the first function of each group.
RAM_GROUPS = {
    ".text.p33_transfer": "p33",
    ".text.power_cancel_sleep": "power",
    ".text.nor_select": "nor",
    ".text.interrupt_lock": "os.lock",
    ".text.interrupt_unlock": "os.unlock",
    ".text.list_remove": "os.core",
    ".text.idle_ticks": "os.idle",
}
RUNTIME = {
    ".runtime.text.libc": "*libc.a:*(.text)",
    ".runtime.text.compiler_rt": "*libcompiler-rt.a:*(.text)",
}

@dataclass(frozen=True)
class Range:
    start: int
    end: int
    section: str
    expected: str
    sdk: bool = False
    selector: str = ""

    @property
    def size(self):
        return self.end - self.start

    @property
    def offset(self):
        if FLASH <= self.start < self.end <= DATA:
            return self.start - FLASH
        if 0 <= self.start < self.end <= END - DATA:
            return self.start + DATA - FLASH
        raise ValueError(f"Invalid range {self}")

def source_ranges(path=LAYOUT, sdk=False):
    seen = set()
    last = 0
    for row in path.read_text().splitlines():
        if not row or row.startswith("#"):
            continue
        start, end, section, expected, *inputs = row.split()
        selector = " ".join(inputs)
        if selector and (not sdk or not re.fullmatch(r"\*(?:\.lto\.o)?\(\.[\w.]+\)", selector)):
            raise ValueError(f"Invalid input selector {selector}")
        item = Range(int(start, 0), int(end, 0), section, expected, sdk, RUNTIME.get(section, selector))
        if (item.start < last or section in seen or expected not in ("open", "exact")
                or not (section in RUNTIME or re.fullmatch(r"\.(text|rodata|data|sdk)\.[.a-zA-Z0-9_]+", section))):
            raise ValueError(f"Overlapping, unsorted or invalid layout at {item}")
        if item.offset + item.size > END - FLASH:
            raise ValueError(f"Out of bounds {item}")
        last = item.end
        seen.add(section)
        yield item

def ranges(sdk=False):
    entries = list(source_ranges())
    if sdk:
        # A vendor entry may replace a whole C implementation in this
        # profile. Reject partial overlaps and never count both bodies.
        vendor = list(source_ranges(Path("reconstruction/sdk.map"), True))
        replaced = {(row.start, row.end) for row in vendor}
        # A mergeable string from the SDK can include a shorter native
        # suffix. Its terminator is also the empty HCI command format.
        suffixes = {(row.section, row.end): row.start for row in vendor if row.section in STRING_POOLS}
        entries = [r for r in entries if (r.start, r.end) not in replaced and
                   suffixes.get((r.section, r.end), r.end) > r.start] + vendor
    previous = 0
    for entry in sorted(entries, key=lambda item: item.start):
        if entry.start < previous:
            raise ValueError(f"Overlapping input at {entry}")
        previous = entry.end
        yield entry

def module_address(functions, size, alignment):
    """Fit an intact translation unit in its span using ELF offsets and sizes."""
    first = functions[0][1].start
    last = functions[-1][1].end
    candidates = Counter()
    sized = Counter()
    for offset, slot, length in functions:
        base = slot.start - offset
        if first <= base and base + size <= last and base % alignment == 0:
            candidates[base] += 1
            if length == slot.size:
                sized[base] += length
    # Maximize the number of anchored entries. On a tie prefer the most
    # same-size code at its intended address, then the first anchor.
    return max(candidates, key=lambda base: (candidates[base], sized[base]), default=None)

def constant_pool(entries, length):
    """Accept a whole constant section only when all its objects line up."""
    start, used = None, 0
    for offset, slot, size in sorted(entries, key=lambda item: item[0]):
        if start is None:
            start = slot
        if offset != used or slot.start != start.start + offset or slot.size != size:
            return None
        used += size
    return start if used == length else None

def local_section(path, section):
    """Disambiguate out-of-line copies of the same static header function."""
    source = Path(path)
    return f".text.{source.parent.name}.{source.stem}.{section.removeprefix('.text.')}"

def plan(objects, output, sdk=False):
    inputs = {}
    wanted = {item.section: item for item in ranges()}

    def add(name, size, selector, address=None):
        if name in inputs:
            raise ValueError(f"Ambiguous input section {name}")
        if address is None and size <= wanted[name].size:
            address = wanted[name].start
        inputs[name] = address, selector

    for obj in objects:
        with obj.open("rb") as f:
            elf = ELFFile(f)
            for section in elf.iter_sections():
                name = section.name
                if name.startswith(".text.") and local_section(obj, name) in wanted:
                    add(local_section(obj, name), section["sh_size"], f'"{obj}"({name})')
                elif name in wanted:
                    add(name, section["sh_size"], f'"{obj}"({name})')
            # Keep each module or SDK code group intact so calls between
            # neighbours retain their original reach.
            symbols = list(elf.get_section_by_name(".symtab").iter_symbols())
            for group in (".text", ".text.classic_rf_code"):
                text = elf.get_section_by_name(group)
                if not text or not text["sh_size"]:
                    continue
                functions = sorted((s["st_value"], ".text." + s.name, s["st_size"]) for s in symbols
                                   if s["st_info"]["type"] == "STT_FUNC"
                                   and elf.get_section(s["st_shndx"]).name == group)
                anchors = []
                for offset, name, length in functions:
                    local = local_section(obj, name)
                    if local in wanted:
                        name = local
                    if name in wanted:
                        anchors.append((offset, wanted[name], length))
                slots = [slot for _, slot, _ in anchors]
                if not slots or any(a.end != b.start for a, b in zip(slots, slots[1:])):
                    raise ValueError(f"Non-contiguous {group} in {obj}")
                base = module_address(anchors, text["sh_size"], text["sh_addralign"])
                if base is not None:
                    add(slots[0].section, text["sh_size"], f'"{obj}"({group})', base)
            # Clang pools small constants by size, even with data sections.
            # Leave the entire SHF_MERGE input intact, including symbol order.
            pools = defaultdict(list)
            for symbol in symbols:
                name = ".rodata." + symbol.name
                if name not in wanted or symbol["st_info"]["type"] != "STT_OBJECT":
                    continue
                index = symbol["st_shndx"]
                if isinstance(index, int) and elf.get_section(index).name.startswith(".rodata.cst"):
                    pools[index].append((symbol["st_value"], wanted[name], symbol["st_size"]))
            for index, entries in pools.items():
                section = elf.get_section(index)
                first = constant_pool(entries, section["sh_size"])
                if first:
                    add(first.section, section["sh_size"], f'"{obj}"({section.name})', first.start)

    # First measure the fixed sections together, including LTO and runtime.
    interface = "rom" if sdk else "imports"
    lines = [f"INCLUDE reconstruction/{interface}.ld", "INCLUDE reconstruction/reset.ld",
             "ENTRY(si_reset)", "EXTERN(spi_ports spi_mux spi_routes crc8_table sbox rcon)",
             "EXTERN(sniff_window bluetooth_settings)", "SECTIONS", "{",
             "  INCLUDE reconstruction/probes.ld", "  INCLUDE reconstruction/ram.ld"]
    lines.append("  INCLUDE reconstruction/data.ld")
    # The TWS synchronous call registry is empty on this board.
    lines.append("  .tws_calls 0x1e2972c : { tws_calls_begin = .; *(.tws_calls) tws_calls_end = .; }")
    catalog = []
    for item in ranges(sdk):
        if item.section.startswith(".data."):
            continue
        address = item.start
        selector = STRING_POOLS.get(item.section, item.selector)
        if item.section in RAM_GROUPS:
            group = RAM_GROUPS[item.section]
            selector = f"*(.ram_code.{group})"
            if group in ("os.lock", "os.unlock"):
                selector += f" KEEP(*(.ram_code.{group}.guard))"
        elif item.section == ".rodata.devices":
            selector = "INCLUDE reconstruction/devices.ld"
        elif item.section == ".rodata.early_services":
            lines.extend([f"  . = {address:#x};", "  INCLUDE reconstruction/init.ld"])
            continue
        elif item.section in (".rodata.system_services", ".rodata.storage_services"):
            # The service tables are contiguous in reconstruction/init.ld.
            continue
        elif item.section == ".rodata.file_systems":
            selector = "INCLUDE reconstruction/file_systems.ld"
        elif item.section == ".rodata.tws_channels":
            selector = "INCLUDE reconstruction/tws_channels.ld"
        elif item.section == ".rodata.stores":
            selector = "INCLUDE reconstruction/stores.ld"
        elif item.section == ".rodata.power_intervals":
            # The LTO unit emits all four intervals as one constant.
            selector = "*.lto.o(.rodata.cst8)"
        elif item.section == ".text.vm_enter":
            selector = "*.lto.o(.text.vm.access)"
        elif item.section == ".text.uppercase":
            selector = "*.lto.o(.text.sd.path)"
        elif item.section == ".text.sleep_timer_usec":
            selector = "*.lto.o(.text.power.interval)"
        elif item.section == ".text.power_resume_clients":
            selector = "*.lto.o(.text.power.resume)"
        elif item.section == ".text.rc_timer_enable":
            selector = "*.lto.o(.text.power.rc)"
        elif item.section == ".text.delay_exponent":
            selector = "*.lto.o(.text.power.clock)"
        elif item.section == ".text.switch_rumble_apply":
            selector = "*.lto.o(.text.switch.reports)"
        elif item.section == ".text.le_features_complete":
            selector = "*.lto.o(.text.le.procedure)"
        elif item.section == ".text.le_find":
            selector = "*.lto.o(.text.le.requests)"
        elif item.section == ".text.le_adv_disable":
            selector = "*.lto.o(.text.le.connection)"
        elif item.section == ".text.le_meta_event":
            selector = "*.lto.o(.text.le.meta)"
        elif item.section == ".text.le_accepted":
            selector = "*.lto.o(.text.le.filter)"
        elif item.section == ".text.le_local_address":
            selector = "*.lto.o(.text.le.advertising)"
        elif item.section == ".text.le_adv_received":
            selector = "*.lto.o(.text.le.host)"
        elif item.section == ".text.le_anchor_write":
            selector = "*.lto.o(.text.le.radio)"
        elif item.section == ".text.le_sleep_event":
            selector = "*.lto.o(.text.le.sleep)"
        elif item.section == ".text.le_cancel_power":
            selector = "*.lto.o(.text.le.slot)"
        elif item.section == ".text.le_slot_alloc":
            selector = "*.lto.o(.text.le.slot.open)"
        elif item.section == ".text.le_tx_refresh":
            selector = "*.lto.o(.text.le.tx)"
        elif item.section == ".text.le_tx_alloc":
            selector = "*.lto.o(.text.le.submit)"
        elif item.section == ".text.le_unlink":
            selector = "*.lto.o(.text.le.queue)"
        elif item.section == ".text.packet_detach":
            selector = "*.lto.o(.text.le.pool)"
        elif item.section == ".text.track_release":
            selector = "*.lto.o(.text.profile.step) */profile/step.o(.text.profile.step)"
        elif item.section == ".text.watchdog_command":
            selector = "*/driver/power.o(.text.power.watchdog)"
        elif item.section == ".text.update_submit":
            selector = "*.lto.o(.text.update.client)"
        elif item.section == ".text.update_read":
            selector = "*.lto.o(.text.update.directory)"
        elif item.section == ".text.stick_average":
            selector = "*.lto.o(.text.input.stick)"
        elif item.section == ".text.join_links":
            selector = "*.lto.o(.text.system.lbuf)"
        elif item.section == ".text.buffer_size":
            selector = "*.lto.o(.text.system.lbuf.query)"
        elif item.section == ".text.sdp_header":
            selector = "*.lto.o(.text.sdp.reply)"
        elif item.section == ".text.radio_rearm_sleep":
            selector = "*.lto.o(.text.controller.port)"
        elif item.section == ".text.clock_enable_scaling":
            selector = "*.lto.o(.text.clock.boot)"
        elif item.section == ".text.pll_apply_dividers":
            selector = "*.lto.o(.text.clock.switch)"
        elif item.section == ".text.heap_allocate":
            selector = "*.lto.o(.text.heap.allocate)"
        elif item.section == ".text.heap_release":
            selector = "*.lto.o(.text.heap.release)"
        elif item.section == ".text.worker_name_id":
            selector = "*.lto.o(.text.thread)"
        elif item.section == ".text.tws_media_build":
            selector = "*.lto.o(.text.tws_media_sync_code)"
        elif item.section == ".text.tws_keys_build":
            selector = "*.lto.o(.text.classic_tws_code.keys)"
        elif item.section == ".text.tws_discard_clocks":
            selector = "*.lto.o(.text.classic_tws_code.data)"
        elif item.section == ".text.tws_tx_alloc":
            selector = "*.lto.o(.text.classic_tws_code.transfer)"
        elif item.section == ".text.activate":
            selector = "*.lto.o(.text.link_task_code)"
        elif item.section == ".text.lmp_request_name":
            selector = "*.lto.o(.text.classic_lmp_code.name)"
        elif item.section == ".text.lmp_address_request":
            selector = "*.lto.o(.text.classic_lmp_code.link)"
        elif item.section == ".text.lmp_by_handle":
            selector = "*.lto.o(.text.classic_lmp_code.handle)"
        elif item.section == ".text.random_fill_words":
            selector = "*.lto.o(.text.classic_lmp_code.common)"
        elif item.section == ".text.radio_voice_trim":
            selector = "*.lto.o(.text.classic_lmp_code.audio)"
        elif item.section == ".text.lmp_role_result":
            selector = "*.lto.o(.text.classic_lmp_code.result)"
        elif item.section == ".text.lmp_switch_prepare":
            selector = "*.lto.o(.text.classic_lmp_code.switch)"
        elif item.section == ".text.sniff_primary":
            selector = "*.lto.o(.text.classic_lmp_code.start)"
        elif item.section == ".text.sniff_schedule":
            selector = "*.lto.o(.text.classic_lmp_code.schedule)"
        elif item.section == ".text.sniff_request_exit":
            selector = "*.lto.o(.text.classic_lmp_code.sniff)"
        elif item.section == ".text.discovery_cancel_alarm":
            selector = "*.lto.o(.text.classic_rf_code.handoff)"
        elif item.section == ".text.radio_stop_page":
            selector = "*.lto.o(.text.classic_rf_code.page)"
        elif item.section == ".text.classic_rx_irq":
            selector = "*.lto.o(.text.classic_rf_code.receive)"
        elif item.section == ".text.radio_test_channel":
            selector = "*.lto.o(.text.classic_rf_code.dut)"
        elif item.section == ".text.radio_start":
            selector = "*.lto.o(.text.bt_rf_code)"
        elif item.section == ".text.afh_apply":
            selector = "*.lto.o(.text.classic_rf_code.afh)"
        elif item.section == ".text.radio_calibrated":
            selector = "*.lto.o(.text.classic_rf_code.offset)"
        elif item.section == ".text.lmp_process":
            selector = "*.lto.o(.text.classic_lmp_code.receive)"
        elif item.section == ".text.radio_link_control":
            selector = "*.lto.o(.text.classic_rf_code.tx)"
        elif item.section == ".text.radio_gain":
            selector = "*.lto.o(.text.classic_rf_code.frame)"
        elif item.section == ".text.radio_scan_gain":
            selector = "*.lto.o(.text.classic_rf_code.discovery)"
        elif item.section == ".text.radio_role_scan_prepare":
            selector = "*.lto.o(.text.classic_rf_code.scan)"
        elif item.section == ".text.radio_receive_limit":
            selector = "*.lto.o(.text.classic_rf_code.link)"
        elif item.section == ".text.radio_voice_disable":
            selector = "*.lto.o(.text.classic_rf_code.voice)"
        elif item.section == ".text.radio_voice_yield":
            selector = "*.lto.o(.text.classic_rf_code.retry)"
        elif item.section == ".text.radio_voice_delay":
            selector = "*.lto.o(.text.classic_rf_code.voice_packet)"
        elif item.section == ".text.radio_voice_type":
            selector = "*.lto.o(.text.classic_rf_code.voice_setup)"
        elif item.section == ".text.mask_even_slots":
            selector = "*.lto.o(.text.classic_rf_code)"
        elif item.section == ".text.timer_assign_id":
            selector = "*.lto.o(.text.system.timer)"
        elif item.section == ".text.usb_write":
            selector = "*.lto.o(.text)"
        elif item.section == ".text.usb_pad_input":
            selector = "*.lto.o(.gpio_ram)"
        elif item.section == ".text.bus_finish":
            selector = "*.lto.o(.text.buttons_trigger)"
        elif item.section == ".text.spi_index":
            selector = "*.lto.o(.spi_code)"
        elif item.section == ".text.cpu_assert_debug":
            selector = f"*.lto.o({item.section})"
        elif (not selector and item.section not in inputs
              and item.section.startswith((".data.", ".rodata."))):
            # Named LTO data appears only during the probe link. Keep
            # native inputs and shared string pools under their own rules.
            selector = f"*.lto.o({item.section})"
        elif not selector:
            address, selector = inputs.get(item.section, (None, ""))
        if item.section == ".rodata.event_hooks":
            selector += " event_hooks_end = .;"
        if item.section == ".rodata.targets":
            selector += " idle_targets_end = .;"
        if item.section == ".rodata.clock_clients":
            selector = "INCLUDE reconstruction/spi.ld " + selector + " clock_clients_end = .;"
        if address is not None:
            load = f"__ram_load + {address:#x}" if address < FLASH else f"{address:#x}"
            rule = f"  {item.section} {address:#x} : AT({load}) {{ {selector} }}"
            # The BR23 global merge pass uses a shared base for the small
            # descriptors in otherwise independent translation units.
            if 0x1E14570 <= address < 0x1E15EC5:
                catalog.append(rule)
                catalog.append(f'  ASSERT(SIZEOF({item.section}) == {item.size}, '
                               f'"Wrong size for {item.section}")')
            else:
                lines.append(rule)
        if item.section == ".rodata.power_intervals":
            lines.append(f'  ASSERT(SIZEOF({item.section}) == {item.size}, "Unexpected LTO interval pool")')
    catalog.extend(["  catalog = ADDR(.rodata.address_fields);",
                    "  report_catalog = ADDR(.rodata.xinput_report_descriptor);",
                    '  ASSERT(report_catalog - catalog == 4108, "BR23 report table offset")',
                    "  report_catalog_end = ADDR(.rodata.sbox) + "
                    "SIZEOF(.rodata.sbox);",
                    "  catalog_end = report_catalog_end;",
                    '  ASSERT(catalog_end - catalog == 6485, "BR23 catalog size")',
                    '  ASSERT(report_catalog_end - report_catalog == 2377, "BR23 report table size")'])
    lines.extend(catalog)
    # Collect the other inputs in scratch sections in the probe only.
    lines.extend(["  /* Measure remaining inputs */", "  . = 0x5000;", "  INCLUDE reconstruction/ramcode.ld",
                  '  ASSERT(. <= 0x6000, "Unplaced RAM helpers overlap stack reservation")',
                  "  .unplaced 0x1e40000 : AT(0x1e40000) { *(.text .text.* .uECC_code) }",
                  "  .constants : { *(.rodata .rodata.* .uECC_const) }",
                  "  . = 0x18000;", "  .variables : { *(.data .data.*) }",
                  "  .zero (NOLOAD) : { *(.bss .bss.* COMMON) }", "}"])
    output.write_text("\n".join(lines) + "\n")

def finish_plan(probe, output, sdk=False):
    import place
    place.plan(probe, output, {item.section: item for item in ranges(sdk)}, FLASH, DATA)

def provider(item, functions, linked_section):
    """Identify the code actually linked, independently of its final address."""
    if item.section in RUNTIME:
        return "runtime" if linked_section else None
    if item.section.startswith(".sdk.text."):
        return "sdk" if linked_section else None
    if not item.section.startswith(".text.") or item.section not in functions:
        return None
    if item.sdk:
        return "sdk"
    if item.section in (".text.si_reset", ".text.rom_restart", ".text.fault_entry",
                        ".text.context_irq", ".text.context_start", ".text.mmu_move",
                        ".text.stack_switch", ".text.interrupt_lock", ".text.interrupt_unlock",
                        ".text.clock_target"):
        return "assembly"
    return "c"


def compare_body(placed, actual, original):
    """Byte positions are comparable only for complete bodies at the original address."""
    if not placed:
        return "unplaced", None
    if len(actual) != len(original):
        return "size", None
    if actual != original:
        return "bytes", sum(a != b for a, b in zip(actual, original))
    return "exact", 0


def compare_image(actual, original, ram_offset, spans=None):
    """Count fixed file positions, including gaps outside the symbol map."""
    if len(actual) != len(original) or not 0 < ram_offset < len(original):
        raise ValueError("Unexpected application geometry")
    changed = bytearray(a != b for a, b in zip(actual, original))
    differences = sum(changed)
    result = dict(equal_bytes=len(original) - differences, different_bytes=differences,
                  ram_bytes=len(original) - ram_offset, ram_different_bytes=sum(changed[ram_offset:]))
    if spans is not None:
        # Compare full factory spans even if a shorter body leaves a tail
        # for padding or another function. Keep symbol comparisons separate.
        sections = Counter()
        end = 0
        for item in sorted(spans, key=lambda item: item.offset):
            start = item.offset
            if start < end or item.size <= 0 or start + item.size > len(changed):
                raise ValueError(f"Invalid factory span {item}")
            end = start + item.size
            count = sum(changed[start:end])
            if count:
                sections[item.section] += count
                changed[start:end] = bytes(item.size)
        gaps = [match.span() for match in re.finditer(b"\x01+", changed)]
        result.update(differences_by_section=sections, differences_outside_sections=gaps)
    return result


def image_regressions(flat):
    """Require a byte-identical SDK image, including fill and reset storage."""
    yield from flat["differences_by_section"]
    if flat["ram_different_bytes"]:
        yield "RAM load image"
    for start, end in flat["differences_outside_sections"]:
        yield f"file gap [{start:#x}, {end:#x})"


# These ranges describe complete archives, SDK sections, merged strings or
# registries. All other ranges must have their own sized ELF symbol, even
# when the linker combines hundreds of them into a single output section.
GROUPS = {
    *RUNTIME, ".sdk.data.auth", ".sdk.data.hash", ".sdk.data.hash_name",
    ".sdk.data.ssp", ".sdk.text.hash", ".sdk.text.pairing",
    ".data.allocator", ".data.voice_state", ".rodata.classic_names",
    ".rodata.no_fields", ".rodata.file_systems", ".rodata.stores", ".rodata.tws_channels",
}


def linked_bodies(elf, spans):
    """Measure linked bodies independently of their expected positions and sizes."""
    wanted = {item.section for item in spans}
    bodies = {}
    sections = {}
    source = None
    for symbol in elf.get_section_by_name(".symtab").iter_symbols():
        kind = symbol["st_info"]["type"]
        if kind == "STT_FILE":
            source = symbol.name
        index = symbol["st_shndx"]
        # ROM aliases may retain STT_FUNC and the archive symbol size.
        if (kind not in ("STT_FUNC", "STT_OBJECT") or not symbol["st_size"]
                or not isinstance(index, int)):
            continue
        if index not in sections:
            section = elf.get_section(index)
            if section["sh_type"] != "SHT_PROGBITS" or not section["sh_flags"] & SH_FLAGS.SHF_ALLOC:
                continue
            sections[index] = section["sh_addr"], section["sh_flags"], section.data()
        base, flags, data = sections[index]
        if kind == "STT_FUNC":
            if not flags & SH_FLAGS.SHF_EXECINSTR:
                continue
            name = ".text." + symbol.name
            if source and symbol["st_info"]["bind"] == "STB_LOCAL":
                local = local_section(source, name)
                if local in wanted:
                    name = local
        else:
            name = (".data." if flags & SH_FLAGS.SHF_WRITE else ".rodata.") + symbol.name
        if name not in wanted or name in GROUPS:
            continue
        start = symbol["st_value"]
        pos = start - base
        end = pos + symbol["st_size"]
        if pos < 0 or end > len(data) or name in bodies:
            raise ValueError(f"Invalid or ambiguous symbol {name}")
        bodies[name] = start, data[pos:end]
    for name in wanted & GROUPS:
        section = elf.get_section_by_name(name)
        if section and section["sh_type"] == "SHT_PROGBITS" and section["sh_flags"] & SH_FLAGS.SHF_ALLOC:
            bodies[name] = section["sh_addr"], section.data()
    return bodies


def check(linked, reference, report, verbose, sdk=False):
    app = reference.read_bytes()
    if len(app) != END - FLASH or hashlib.sha256(app).hexdigest() != APPLICATION_SHA:
        raise ValueError("Wrong factory application")
    spans = tuple(ranges(sdk))
    results, failed = [], []
    totals = Counter()
    with linked.open("rb") as f:
        bodies = linked_bodies(ELFFile(f), spans)
    for item in spans:
        code = item.section in RUNTIME or item.section.startswith((".text.", ".sdk.text."))
        address, actual = bodies.get(item.section, (None, b""))
        original = app[item.offset:item.offset + item.size]
        status, different = compare_body(address == item.start, actual, original)
        if status == "exact":
            category = "code" if code else "data"
            totals[category] += item.size
            if item.section in RUNTIME:
                totals["runtime_code"] += item.size
            if item.sdk:
                totals["sdk_" + category] += item.size
        if item.expected == "exact" and status != "exact":
            failed.append(item.section)
        if verbose:
            print(f"{item.start:07x} {item.section:40} {status:9} {len(actual):5}/{item.size}")
        results.append(dict(section=item.section, address=item.start, offset=item.offset,
                            size=item.size, status=status, placed_bytes=len(actual),
                            different_bytes=different,
                            provider=provider(item, bodies, bool(actual))))
        totals[status] += 1
    size = len(app)
    exact = totals["code"] + totals["data"]
    summary = dict(application_bytes=size, exact_bytes=exact, counts=totals, ranges=results)
    if sdk:
        image = build_image(linked)
        flat = compare_image(image, app, DATA - FLASH, spans)
        flat["sha256"] = hashlib.sha256(image).hexdigest()
        summary["flat_image"] = flat
        failed.extend(image_regressions(flat))
    report.write_text(json.dumps(summary, indent=2) + "\n")
    print(f"SI layout link: {totals['exact']}/{len(results)} exact ranges, "
          f"covering {exact} bytes ({exact / size:.2%} of the file)")
    print(f"Exact code: {totals['code']} bytes ({totals['code'] / size:.2%} of application), "
          f"exact data: {totals['data']} bytes ({totals['data'] / size:.2%})")
    print(f"Toolchain runtime subset: {totals['runtime_code']} code bytes")
    if sdk:
        print(f"SDK subset: {totals['sdk_code']} code and {totals['sdk_data']} data bytes")
        print(f"Flat image: {flat['equal_bytes']}/{size} equal byte positions "
              f"({flat['equal_bytes'] / size:.2%}), {flat['different_bytes']} different "
              f"({flat['ram_different_bytes']} in {flat['ram_bytes']} RAM load bytes)")
    print(f"Unmatched layout entries: {totals['size']} size, {totals['bytes']} content, "
          f"{totals['unplaced']} unplaced. See {report}")
    if failed:
        raise SystemExit("Regressed ranges: " + ", ".join(dict.fromkeys(failed)))

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(required=True)
    generate = sub.add_parser("plan")
    generate.add_argument("--sdk", action="store_true")
    generate.add_argument("output", type=Path)
    generate.add_argument("objects", type=Path, nargs="+")
    generate.set_defaults(run=plan)
    finish = sub.add_parser("place")
    finish.add_argument("--sdk", action="store_true")
    finish.add_argument("probe", type=Path)
    finish.add_argument("output", type=Path)
    finish.set_defaults(run=finish_plan)
    verify = sub.add_parser("check")
    verify.add_argument("--sdk", action="store_true")
    verify.add_argument("linked", type=Path)
    verify.add_argument("reference", type=Path)
    verify.add_argument("report", type=Path)
    verify.add_argument("-v", "--verbose", action="store_true")
    verify.set_defaults(run=check)
    args = vars(parser.parse_args())
    args.pop("run")(**args)
