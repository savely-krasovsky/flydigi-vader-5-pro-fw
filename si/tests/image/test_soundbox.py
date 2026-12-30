"""ABI checks for the image linked with Soundbox drivers."""

import re

from elftools.elf.elffile import ELFFile

from addresses import Types


def test_shared_radio_config(elf, si):
    # The RF setter and the SI controller must use one instance of the
    # same data. Compare the original definition before the link aliases it.
    with elf.with_name("setup.elf").open("rb") as stream:
        original = ELFFile(stream)
        types = Types(original)
        data = original.get_section_by_name(".bt_rf_data").data()
    address, size = si.image.objects["radio_config"]
    assert si.image.objects["rf"] == (address, size)
    assert types.variables["rf"][0] == size
    assert si.load(address, size) == data
    sdk = types.records[types.variables["rf"][1]]["members"]
    linked = si.image.layout["records"]["RadioConfig"]["members"]
    for name in ("cap_l", "cap_r"):
        assert sdk[name] == linked[name]


def test_system_archive(elf):
    # Keep SI's port and timer services even if another SDK symbol becomes unresolved.
    link_map = elf.with_suffix(".map").read_text()
    members = re.findall(r"^.+/system\.a\(([^()]+)\)$", link_map, re.MULTILINE)
    assert sorted(members) == ["hwi.o", "list.o"]
