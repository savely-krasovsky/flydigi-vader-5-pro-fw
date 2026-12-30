"""ABI checks for the image linked with Soundbox drivers."""

import re

from elftools.elf.elffile import ELFFile

from lines import source_lines


def test_shared_radio_config(elf, si):
    # The RF object in the RAM load image must be the table from the SDK.
    with (elf.parent / "tests/stock-rf.o").open("rb") as stream:
        original = ELFFile(stream)
        symbol, = original.get_section_by_name(".symtab").get_symbol_by_name("rf")
        section = original.get_section(symbol["st_shndx"])
        assert section.name == ".bt_rf_data"
        start = symbol["st_value"] - section["sh_addr"]
        data = section.data()[start:start + symbol["st_size"]]
    address, size = si.image.objects["rf"]
    assert size == len(data) == 1028
    assert si.load(address, size) == data
    assert "radio_config" not in si.image.objects


def test_platform_archive(elf):
    # Keep SI's port and timer services even if another SDK symbol becomes unresolved.
    link_map = elf.with_suffix(".map").read_text()
    # For short archive paths ld puts the inclusion reason on the same line.
    members = re.findall(r"^.+/br23\.a\(([^()]+)\)(?:[ \t]+\(--whole-archive\))?$",
                         link_map, re.MULTILINE)
    assert sorted(members) == [
        "ASCII_lib.o", "RF.o", "analog.o", "app_core.o", "authentication.o", "cfg_bin.o",
        "cfg_btif.o", "circular_buf.o", "crc16.o", "device_api.o",
        "efuse.o", "gpio.o", "hwi.o", "init.o", "lbuf.o", "list.o", "lp_timer_hw.o",
        "main.o", "memory.o", "misc_hw.o",
        "p33.o", "pmalloc.o", "queue.o", "rtc.o", "sbrk.o", "syscfg_api.o", "task.o", "usb.o", "usb_phy.o", "wdt.o",
    ]


def test_driver_sources_in_line_report(elf):
    with elf.open("rb") as stream:
        files = source_lines(ELFFile(stream), elf.parent)
    assert all(0 not in rows for rows in files.values())
    for entry in (elf.parent / "soundbox/.patched").read_text().splitlines():
        if entry.endswith(".c"):
            _, source = entry.split()
            assert f"soundbox/{source}" in files
