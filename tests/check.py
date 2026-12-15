"""Check the linked image, emulator behaviour and an independent clean rebuild."""

import hashlib
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import Mock

from match import (
    BUILD, DRIVER, ELF, ROOT, TARGET, elf_rows, linked_sections, package,
)


def run(script, *args):
    print("\n>>>", script, *args, flush=True)
    subprocess.run([sys.executable, "-B", ROOT / "tests" / script, *args], cwd=ROOT, check=True)


def check_link_map():
    """Both TC32 host toolchains must attribute the same linked sections."""
    elf = ELF.read_bytes()
    path = ELF.with_suffix(".map")
    rows = list(linked_sections(elf, path))
    ram = {obj for _, section, obj, _ in rows if section == ".ram_code"}
    for member in ("pm.o", "pm_32k_rc.o", "rf_drv.o", "otp_read.o"):
        assert f"{DRIVER.name}({member})" in ram, member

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


def check_driver():
    if hashlib.sha256(DRIVER.read_bytes()).hexdigest() != (
        "8fe73eb9f6994715ff113eabfbcf3dca6ae177825e3478686e5c204e5605e61a"
    ):
        raise AssertionError("expected the unmodified B80 SDK 3.6.0 library")


def check_packer(packer):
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


def main():
    run("test_image.py")
    check_driver()
    check_link_map()
    check_packer(BUILD / "image-crc.exe")
    run("test_pm.py")
    run("test_routines.py")
    run("test_settings.py")
    run("test_radio_setup.py")
    run("test_usb_setup.py")
    run("test_usb_commands.py")
    run("test_queue_behavior.py")
    run("test_image_crc.py")
    run("test_update.py")
    controller_tests = (
        "selector",
        "tx",
        "input_path",
        "storage",
        "cycle",
        "dispatch",
    )
    for suite in controller_tests if TARGET == "controller" else ("receiver",):
        run(f"test_{suite}.py")
    run("test_clean.py")
    data = ELF.with_suffix(".bin").read_bytes()
    print(f"PASS {TARGET}: {len(data)} bytes, SHA-256 {hashlib.sha256(data).hexdigest()}")


if __name__ == "__main__":
    main()
