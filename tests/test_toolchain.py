"""Check what the build took from the toolchain: the sections the linker map
attributes, the SDK's driver library and the image packer."""

import hashlib
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import Mock

from match import BUILD, ELF, LIBRARY, PINNED, elf_rows, linked_sections, package


def test_link_map():
    """Both TC32 host toolchains must attribute the same linked sections."""
    elf = ELF.read_bytes()
    path = ELF.with_suffix(".map")
    rows = list(linked_sections(elf, path))
    # Every driver section in RAM must resolve to the library member it came from.
    driver_ram = {obj for _, section, obj, _ in rows
                  if section == ".ram_code" and obj.endswith(")")}
    members = ("otp", "otp_base", "otp_read", "pm", "pm_32k_rc", "rf_drv")
    if driver_ram != {f"{LIBRARY.name}({member}.o)" for member in members}:
        raise AssertionError(("unexpected driver attribution", driver_ram))

    # Recreate both object-name formats independently of the local host.
    for linux in (False, True):
        lines = ["Linker script and memory map"]
        sections = iter(rows)
        for _, vma, name, data in elf_rows(elf):
            lines.append(name)
            offset = 0
            while offset < len(data):
                _, section, obj, body = next(sections)
                if linux and obj.endswith(")"):
                    obj = "tc32-elf-ld generated"
                if linux:
                    obj = "ok now generated...\n" + obj
                lines.append(f" {section} {vma + offset:#x} {len(body):#x} {obj}")
                offset += len(body)
        fixture = Mock(wraps=path)
        fixture.read_text.return_value = "\n".join(lines)
        if list(linked_sections(elf, fixture)) != rows:
            raise AssertionError(("different linker map attribution", linux))
    print("Windows and Linux TC32 map formats agree on", len(rows), "sections")


def test_driver():
    """The image links the SDK's own driver library, unchanged."""
    version = PINNED["F5_SDK_VERSION"]
    if hashlib.sha256(LIBRARY.read_bytes()).hexdigest() != PINNED["F5_SDK_LIB_SHA256"]:
        raise AssertionError(f"expected B80 SDK {version} library")
    if f"{LIBRARY.name}(pm.o)" not in ELF.with_suffix(".map").read_text():
        raise AssertionError("linker did not take pm.o from the SDK library")
    print(f"{LIBRARY.name}: SDK {version} library, linked as shipped")


def test_packer():
    packer = BUILD / "image-crc.exe"
    # Hold the boot header valid on both sides of each size limit.
    with TemporaryDirectory() as tmp:
        src = Path(tmp) / "input.raw"
        for size in (31, 32, 33, 65519, 65520, 65521):
            raw = bytearray(size)
            raw[8:12] = b"KNLT"
            raw[24:28] = size.to_bytes(4, "little")
            src.write_bytes(raw)
            dst = src.with_name(f"{size}.bin")
            result = subprocess.run([packer, src, dst], capture_output=True)
            if size in (31, 65521):
                assert result.returncode == 1 and not dst.exists(), size
                try:
                    package(raw)
                except ValueError:
                    continue
                raise AssertionError(("accepted invalid raw size", size))
            result.check_returncode()
            assert dst.read_bytes() == package(raw), size
    print("C and Python packers agree at both B80 image size limits")
