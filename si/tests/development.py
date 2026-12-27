"""Exercise ordinary C code and state in a separately linked test image."""

import sys
from pathlib import Path

from boot_contract import check_board, check_geometry, prepare_loader
from diff_dongle import boot_model
from image_boot import load_flat
from machine import DATA, DATA_SIZE, FLASH, require


def check_limits(symbols):
    # Check the last legal word and the next one for each flash layout.
    for development, growth in ((0, 0), (1, 2164)):
        load = DATA + growth
        trial = dict(symbols, __relocate_cfg=development, __ram_load=load,
                     __flash_end=load, __external_load=load + DATA_SIZE)
        check_geometry(trial, load + DATA_SIZE - FLASH)
        for key in ("__ram_load", "__flash_end", "__external_load"):
            trial[key] += 4
        try:
            check_geometry(trial, load + DATA_SIZE - FLASH + 4)
        except AssertionError:
            continue
        raise AssertionError("Accepted program beyond the file area")


def check(elf, binary):
    image, symbols, _ = load_flat(elf, binary)
    require(symbols["__relocate_cfg"] == 1, "Development profile")
    check_limits(symbols)
    cpu = boot_model()(app=image)
    cpu.symbols.update(symbols)
    prepare_loader(cpu)
    cpu.launch(19, 3)
    cpu.start_host(19, 3)
    check_board(cpu)

    # The serial number starts at one, the history at zero. Cross the
    # ring boundary and exercise both ends of the lookup table.
    require(cpu.call("sample_mean", 16) == 0, "Uninitialized history")
    require(cpu.call("sample_report", 1024) == 0, "Invalid index")
    history = []
    inputs = (0, 1, 511, 1023) * 4 + (1023, 511, 0, 1)
    for serial, index in enumerate(inputs, 1):
        history.append({0: 7, 511: 91, 1023: 4095}.get(index, 0))
        expected = serial << 16 | sum(history[-16:])
        require(cpu.call("sample_report", index) == expected, "Sequence and running sum")
        require(cpu.call("sample_mean", 3) == sum(history[-3:]) // 3, "History after report")
    print(f"Development: {len(history)} reports, {symbols['__ram_load'] - DATA} extra bytes")


if __name__ == "__main__":
    check(Path(sys.argv[1]), Path(sys.argv[2]))
