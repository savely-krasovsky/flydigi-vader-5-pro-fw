"""Check storage priorities independently of the reference image."""

from binascii import crc_hqx

import pytest

from addresses import at, field, size
from files import BTIF, CONFIG, ERASED, Files, entry
from storage import ADDRESS, BUFFER, Routing


@pytest.fixture
def routing(elf):
    return Routing(elf=elf)


@pytest.fixture
def addresses(elf):
    machine = Files(elf=elf)
    machine.call("syscfg_btif_init")
    return machine


def test_port(routing):
    routing.store(BUFFER, b"123456789")
    assert routing.call("CRC16", BUFFER, 9) == 0x31C3
    assert routing.call("CRC16", BUFFER, 0) == 0


def test_address(routing):
    address = b"abcdef"
    routing.store(ADDRESS, address + crc_hqx(address, 0).to_bytes(2, "big"))
    assert routing.call("syscfg_read", 102, BUFFER, 5) == 0
    assert routing.events == []
    assert routing.call("syscfg_read", 102, BUFFER, 8) == 6
    assert routing.events == []
    assert routing.load(BUFFER, 6) == address


def test_backend_registry(routing):
    symbols = routing.symbols
    stores = (
        ("cfg_btif", "syscfg_btif_init", "btif_eara_check_id", "btif_area_read",
         "btif_area_write", None, None, None),
        ("cfg_vm", "vm_start", "vm_accept", "vm_read", "vm_write", "vm_write_dma", None, None),
        ("cfg_bin", "syscfg_file_init", "syscfg_bin_check_id", "syscfg_bin_read", None, None,
         "syscfg_bin_group_read", "syscfg_bin_ptr_read"),
    )
    assert field("_btif_cfg.mutex") == 4 and size("btif_cfg") == 4 + size("Queue")
    cursor = symbols["syscfg_ops_begin"]
    for name, *callbacks in stores:
        assert symbols[name] == cursor
        assert routing.read(cursor, "7I") == tuple(symbols[c] if c else 0 for c in callbacks)
        cursor += 28
    assert cursor == symbols["syscfg_ops_end"]


def test_file_system_registry(routing):
    symbols = routing.symbols
    operations = (
        "sdfile_name", "sd_mount", None, None, None, None,
        "sd_open", "sd_read", "sd_write", "sd_seek", "sd_length", "sd_tell",
        None, "sd_get_name", None, "sd_close", None, None, None, None,
        None, None, "sd_attributes", None, None,
    )
    start = symbols["vfs_ops_begin"]
    assert start == symbols["sdfile_ops"]
    assert symbols["vfs_ops_end"] - start == 4 * len(operations)
    assert routing.read(start, "25I") == tuple(symbols[name] if name else 0 for name in operations)


def test_component_clips_name_and_advances_past_full_path_segment(routing):
    routing.store(BUFFER, b"/aBcdefghijklmnopqr/next\0")
    routing.store(BUFFER+32, b"?"*17)
    cursor = routing.call("sd_path_component", BUFFER, BUFFER+32)
    assert routing.load(BUFFER+32, 17) == b"ABCDEFGHIJKLMNO\0?"
    assert routing.load(cursor, 5) == b"next\0"


def test_wildcard_consumes_pattern_positions_through_dot(routing):
    for pattern, status in ((b"t?sT.AbC", 0), (b"*----abc", 0), (b"*.abc", -1)):
        routing.write(BUFFER, "16s16s", b"test.abc", pattern)
        actual = routing.call("sd_name_compare", BUFFER, BUFFER+16)
        assert actual == status & 0xFFFFFFFF


def test_acceptance_recheck(routing):
    routing.response = 4
    routing.script_accept("address", [2, 2])
    routing.script_accept("vm", [1, 0, 1])
    routing.script_accept("config", [1])
    assert routing.call("syscfg_read", 121, BUFFER, 32) == 4
    assert routing.events == [
        ("address", "accept", 121, 2),
        ("vm", "accept", 121, 1),
        ("vm", "accept", 121, 0),
        ("config", "accept", 121, 1),
        ("config", "read", 121, BUFFER, 32),
    ]
    assert routing.call("syscfg_write", 121, BUFFER, 32) == 4
    assert routing.events == [
        ("address", "accept", 121, 2),
        ("vm", "accept", 121, 1),
        ("vm", "write", 121, BUFFER, 32),
    ]


def test_precedence(routing):
    routing.response = -1
    routing.call("syscfg_tools_init")
    assert routing.events == [(s, "start") for s in ("address", "vm", "config")]
    for key, sources in ((21, ["vm"]), (121, ["vm", "config"]), (128, ["config", "config"]),
                         (512, ["config"]), (102, ["address", "config"])):
        routing.call("syscfg_read", key, BUFFER, 6)
        assert [e[0] for e in routing.events] == sources
    assert routing.call("syscfg_write", 512, BUFFER, 6) == 0
    assert routing.events == []


def test_gamepad_btif_keys(addresses):
    keys = {key for key in range(100, 128) if addresses.call("btif_eara_check_id", key)}
    assert keys == {102, 110}


def test_write_once(addresses):
    addresses.store(BUFFER, b"abcdef")
    assert addresses.call("btif_area_write", 110, BUFFER, 3, budget=50000) == 3
    assert addresses.load(BTIF, 20) == b"\xff"*10 + entry(110, b"abc\0\0\0")
    assert addresses.call("btif_area_write", 110, BUFFER, 6) == (-247) & 0xFFFFFFFF
    assert addresses.call("btif_area_read", 110, BUFFER, 6) == 6
    assert addresses.load(BUFFER, 6) == b"abc\0\0\0"


def test_slots_are_independently_bounded(addresses):
    addresses.store(BUFFER, b"abcdefg")
    assert addresses.call("btif_area_write", 102, BUFFER, 65535, budget=50000) == 6
    assert addresses.call("btif_area_write", 110, BUFFER + 1, 6, budget=50000) == 6
    assert addresses.load(BTIF, 20) == entry(102, b"abcdef") + entry(110, b"bcdefg")
    assert addresses.opened is None


def test_damaged_slot_stays_occupied_until_startup(addresses):
    damaged = entry(102, b"abcdef")[:-1] + b"x"
    addresses.store(BTIF, damaged)
    assert addresses.call("btif_area_read", 102, BUFFER, 6) == (-243) & 0xFFFFFFFF
    assert addresses.call("btif_area_write", 102, BUFFER, 6) == (-247) & 0xFFFFFFFF
    assert addresses.load(BTIF, 10) == damaged


def test_slot_identifies_key(addresses):
    addresses.store(BTIF, entry(110, b"abcdef"))
    assert addresses.call("syscfg_read", 102, BUFFER, 6) == 6
    assert addresses.load(BUFFER, 6) == b"abcdef"


def test_shared_erase(addresses):
    addresses.store(BTIF, entry(102, b"abcdef") + bytes(10) + bytes(600))
    addresses.write(at("boot_info", "vm.alignment"), "B", 1)
    addresses.call("syscfg_btif_init")
    assert addresses.events[-2:] == [("erase", 204, 0x1C0000), ("erase", 204, 0x1C0100)]
    assert addresses.load(BTIF, 513) == ERASED[:512] + b"\0"


def test_override_and_fallback(elf):
    si = Files(elf=elf)
    defaults = entry(121, b"base") + entry(122, b"calibration")
    si.size[CONFIG] = 4 + len(defaults)
    si.store(CONFIG + 4, defaults)
    override = entry(121, b"local")
    si.write(BTIF + 512, "I", len(override))
    si.store(BTIF + 516, override)
    assert si.call("syscfg_file_init") == 0
    assert si.call("syscfg_bin_read", 121, BUFFER, 32) == 5
    assert si.load(BUFFER, 5) == b"local"
    assert si.call("syscfg_bin_read", 122, BUFFER, 32) == 11
    assert si.load(BUFFER, 11) == b"calibration"
    si.store(BTIF + 520, b"!")
    assert si.call("syscfg_bin_read", 121, BUFFER, 32) == 4
    assert si.load(BUFFER, 4) == b"base"


def test_override_length_limit(elf):
    for length in (800, 801):
        si = Files(elf=elf)
        defaults = entry(121, b"base")
        si.size[CONFIG] = 4 + len(defaults)
        si.store(CONFIG + 4, defaults)
        override = entry(121, bytes(length))
        si.write(BTIF + 512, "I", len(override))
        si.store(BTIF + 516, override)
        assert si.call("syscfg_file_init", budget=50000) == 0
        actual = si.call("syscfg_bin_read", 121, BUFFER, 800, budget=50000)
        assert actual == (800 if length == 800 else 4)
        assert si.load(BUFFER, actual) == (bytes(800) if length == 800 else b"base")


def test_indexed_names(elf):
    si = Files(elf=elf)
    names = bytes(33*19) + b"\1" + b"controller".ljust(32, b"\0")
    si.store(CONFIG + 4, entry(101, names))
    si.call("syscfg_file_init")
    assert si.call("syscfg_bin_read", 101, BUFFER, 32, budget=20000) == (-251) & 0xFFFFFFFF
    assert si.call("syscfg_bin_group_read", 101, BUFFER, 32, 19, budget=20000) == 32
    assert si.load(BUFFER, 10) == b"controller"
    assert si.call("syscfg_bin_group_read", 101, BUFFER, 32, 20) == (-250) & 0xFFFFFFFF
