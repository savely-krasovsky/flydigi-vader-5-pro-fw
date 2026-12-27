"""Boot the flat file. Use ELF symbols only for breakpoints and address checks."""

import argparse
import itertools
from pathlib import Path

from elftools.elf.elffile import ELFFile

from board import CONTROLLER, packet
from boot_contract import check_board, check_flat, compare_initial_data, prepare_loader
from diff_dongle import boot_model, boot_pointers, check_hci, compare_state
from diff_reset import copied_zeros
from machine import FLASH, reference, require


def load_flat(elf, binary):
    """Verify the flash and RAM content before booting the flat file."""
    image = binary.read_bytes()
    with elf.open("rb") as stream:
        obj = ELFFile(stream)
        relocated = obj.get_section_by_name(".application") is not None
        symbols = {s.name: s["st_value"] for s in
                   obj.get_section_by_name(".symtab").iter_symbols() if s.name}
        check_flat(obj, symbols, image)
        for name, start, size in copied_zeros(obj):
            offset = symbols["__ram_load"] - FLASH + start
            require(image[offset:offset + size] == bytes(size), f"{name} in the RAM load image")
    return image, symbols, relocated


def run(elf, binary, stock):
    image, symbols, relocated = load_flat(elf, binary)
    if stock is not None:
        app = reference(stock)
        require(len(image) == len(app), "The comparison needs the original RAM load address")
        pointers = boot_pointers(symbols, relocated=relocated)
        compare_initial_data(app, image, symbols, pointers)
        equal = sum(a == b for a, b in zip(image, app, strict=True))
        zeros = sum(a == b == 0 for a, b in zip(image, app, strict=True))
        print(f"Raw file: {equal}/{len(app)} equal positions ({equal/len(app):.2%}), "
              f"including {zeros} coincident zeros")
    Boot = boot_model()
    boots = frames = transfers = hci = 0
    for mode, action in itertools.product((15, 18, 19, 20), (1, 3)):
        rebuilt = Boot(app=image)
        rebuilt.symbols.update(symbols)
        prepare_loader(rebuilt)
        rebuilt.launch(mode, action)
        if stock is not None:
            original = Boot(app=app)
            prepare_loader(original)
            original.launch(mode, action)
            compare_state(original, rebuilt, pointers)
        trace = rebuilt.start_host(mode, action)
        check_board(rebuilt)
        check_hci(trace, mode, action)
        require(rebuilt.read(CONTROLLER+92, "B") == (mode,), "Restored mode")
        hci += len(trace)
        if stock is not None:
            require(trace == original.start_host(mode, action), "HCI traffic")
            check_board(original)
            compare_state(original, rebuilt, pointers)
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
                    compare_state(original, rebuilt, pointers)
                frames += 1
        require(rebuilt.switches >= 40, "Context switches")
        if stock is not None:
            require(rebuilt.switches == original.switches, "Switch count")
        boots += 1
    print(f"Image: {boots} boots, {hci} HCI packets, {transfers} SPI transfers, {frames} frames")

    if stock is not None:
        from first_boot import compare_empty
        from nor_boot import compare_volume
        compare_empty(app, image, symbols, pointers)
        compare_volume(app, image, symbols, pointers)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("binary", type=Path)
    parser.add_argument("stock", nargs="?", type=Path)
    run(**vars(parser.parse_args()))
