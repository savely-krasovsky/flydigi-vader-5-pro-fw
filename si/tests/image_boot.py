"""Boot the flat file. Use ELF symbols only for breakpoints and address checks."""

import argparse
import itertools
from pathlib import Path

from elftools.elf.elffile import ELFFile

from board import CONTROLLER, packet
from diff_classic_start import EXCHANGE
from diff_dongle import boot_model, check_hci, check_peripherals
from diff_le import EXCHANGE as LE_EXCHANGE
from diff_reset import copied_zeros
from machine import FLASH, DATA, DATA_SIZE, reference, require

# Check pointer values by symbol at these exact fields. All other bytes
# in the startup windows, including null pointers, must match directly.
POINTERS = {
    CONTROLLER+260: "exchange_report", CONTROLLER+264: "command_receive",
    CONTROLLER+268: "mapping_validate", CONTROLLER+272: "dongle_random",
    CONTROLLER+276: "frame_stage", CONTROLLER+372: "bus_select",
    CONTROLLER+404: "charger_input_wake", CONTROLLER+408: "charger_full_wake",
    CONTROLLER+1212: "idle_ops",
    0x4D48: "controller_start", 0x4D4C: "controller_stop",
    0x4D50: "controller_wait", 0x4D54: "controller_wake",
    0x4F80: "dongle_name", 0x4F90: "dongle_ops", 0x4FA0: "idle_app_name",
    0x4FB0: "idle_app_ops", 0xE570: "h4_controller", 0xF404: "advertiser_callbacks",
}


def state_differences(original, rebuilt, addresses):
    differences = {}
    for start, size in ((CONTROLLER, 6000), (0x2A35, 900), (0x493C, 1028), (0x4D40, 0x218),
                        (0x4F74, 64), (0x6A0C, 64), (0x11694, 0x1E8), (0xE570, 8),
                        (EXCHANGE, 5128), (LE_EXCHANGE, 0x2140)):
        left, right = original.load(start, size), rebuilt.load(start, size)
        if left == right:
            continue
        for offset in range(0, size, 4):
            old = left[offset:offset+4]
            new = right[offset:offset+4]
            if old != new:
                where = start+offset
                name = POINTERS.get(where)
                if name:
                    require(int.from_bytes(old, "little") == addresses[name] and
                            int.from_bytes(new, "little") == rebuilt.symbols[name],
                            f"Unexpected pointer at {where:#x}")
                else:
                    for i, (a, b) in enumerate(zip(old, new, strict=True)):
                        if a != b:
                            differences[where+i] = a, b
    check_peripherals(original, rebuilt)
    return differences


def compare_state(original, rebuilt, addresses):
    differences = state_differences(original, rebuilt, addresses)
    if differences:
        raise AssertionError(f"Unexpected image difference at {min(differences):#x}")


def run(elf, binary, stock):
    image = binary.read_bytes()
    require(len(image) == DATA + DATA_SIZE - FLASH, "Application length")
    with elf.open("rb") as stream:
        obj = ELFFile(stream)
        relocated = obj.get_section_by_name(".application") is not None
        for name, start, size in copied_zeros(obj):
            offset = DATA - FLASH + start
            require(image[offset:offset + size] == bytes(size), f"{name} in the RAM load image")
        symbols = {s.name: s["st_value"] for s in
                   obj.get_section_by_name(".symtab").iter_symbols() if s.name}
    require(symbols["si_reset"] == FLASH, "Image reset vector")
    if stock is not None:
        app = reference(stock)
        addresses = {}
        for line in Path("reconstruction/layout.map").read_text().splitlines():
            if line.startswith("0x"):
                address, _, section, _ = line.split()
                addresses[section.split(".", 2)[2]] = int(address, 16)
        equal = sum(a == b for a, b in zip(image, app, strict=True))
        zeros = sum(a == b == 0 for a, b in zip(image, app, strict=True))
        print(f"Raw file: {equal}/{len(app)} equal positions ({equal/len(app):.2%}), "
              f"including {zeros} coincident zeros")
    Boot = boot_model()
    boots = frames = transfers = hci = 0
    for mode, action in itertools.product((15, 18, 19, 20), (1, 3)):
        rebuilt = Boot(app=image)
        rebuilt.symbols.update(symbols)
        require(not any(FLASH <= pc < DATA for pc in rebuilt.hooks), "Application hook")
        rebuilt.launch(mode, action)
        if stock is not None:
            original = Boot(app=app)
            original.launch(mode, action)
            compare_state(original, rebuilt, addresses)
        trace = rebuilt.start_host(mode, action)
        check_hci(trace, mode, action)
        require(rebuilt.read(CONTROLLER+92, "B") == (mode,), "Restored mode")
        hci += len(trace)
        if stock is not None:
            require(trace == original.start_host(mode, action), "HCI traffic")
            compare_state(original, rebuilt, addresses)
        for frame in range(4):
            sample = bytes((8, 3, 40, 136, 255, 1 << frame)) + bytes(18)
            request = packet(0x24, sample)
            answer = rebuilt.transaction(request)
            require(rebuilt.load(CONTROLLER+944, 24) == sample, "Main sample")
            if stock is not None:
                require(original.transaction(request) == answer, "SPI reply")
            transfers += 1
            for _ in range(10):
                result = rebuilt.next_frame()
                require(sum(kind == "led" for kind, _ in result) == 1, "LED update")
                if stock is not None:
                    require(original.next_frame() == result, "Input and LED trace")
                    compare_state(original, rebuilt, addresses)
                frames += 1
        require(rebuilt.switches >= 40, "Context switches")
        if stock is not None:
            require(rebuilt.switches == original.switches, "Switch count")
        boots += 1
    print(f"Image: {boots} boots, {hci} HCI packets, {transfers} SPI transfers, {frames} frames")

    if stock is not None:
        from first_boot import compare_empty
        compare_empty(app, image, symbols, addresses, state_differences, relocated=relocated)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("binary", type=Path)
    parser.add_argument("stock", nargs="?", type=Path)
    run(**vars(parser.parse_args()))
