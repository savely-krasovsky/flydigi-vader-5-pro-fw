"""Boot the flat file. Use ELF symbols only for breakpoints and address checks."""

import itertools

from elftools.elf.elffile import ELFFile

from board import controller, packet
from boot_contract import check_board, check_flat, compare_initial_data, prepare_loader
from machine import FLASH, require
from test_diff_dongle import boot_model, boot_pointers, check_hci, compare_state
from test_diff_reset import copied_zeros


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


def boot(elf, binary, app=None):
    image, symbols, relocated = load_flat(elf, binary)
    if app is not None:
        pointers = boot_pointers(symbols, relocated=relocated)
        compare_initial_data(app, image, symbols, pointers)
    Boot = boot_model()
    for mode, action in itertools.product((15, 18, 19, 20), (1, 3)):
        rebuilt = Boot(app=image, names=elf)
        prepare_loader(rebuilt)
        rebuilt.launch(mode, action)
        if app is not None:
            original = Boot(app=app)
            prepare_loader(original)
            original.launch(mode, action)
            compare_state(original, rebuilt, pointers)
        trace = rebuilt.start_host(mode, action)
        check_board(rebuilt)
        check_hci(trace, mode, action)
        require(rebuilt.read(controller("mode"), "B") == (mode,), "Restored mode")
        if app is not None:
            require(trace == original.start_host(mode, action), "HCI traffic")
            check_board(original)
            compare_state(original, rebuilt, pointers)
        for frame in range(4):
            sample = bytes((8, 3, 40, 136, 255, 1 << frame)) + bytes(18)
            request = packet(0x24, sample)
            answer = rebuilt.transaction(request)
            require(rebuilt.load(controller("sample"), 24) == sample, "Main sample")
            if app is not None:
                require(original.transaction(request) == answer, "SPI reply")
            for _ in range(10):
                result = rebuilt.next_frame()
                require(sum(kind == "led" for kind, _ in result) == 1, "LED update")
                if app is not None:
                    require(original.next_frame() == result, "Input and LED trace")
                    compare_state(original, rebuilt, pointers)
        require(rebuilt.switches >= 40, "Context switches")
        if app is not None:
            require(rebuilt.switches == original.switches, "Switch count")
    if app is not None:
        from first_boot import compare_empty
        from nor_boot import compare_volume
        compare_empty(app, image, elf, pointers)
        compare_volume(app, image, elf, pointers)
