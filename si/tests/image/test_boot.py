"""Boot the flat file of the image under test."""

from image_boot import boot
from machine import DATA, DATA_SIZE, FLASH
from nor_boot import VolumeBoot


def test_boot(elf, binary):
    boot(elf, binary)


def test_nor_boot(elf, binary):
    # Keep cfg_tool.bin at its 3.6.0.5 offset even with a shorter application.
    image = binary.read_bytes().ljust(DATA + DATA_SIZE - FLASH, b"\xff")
    saved = VolumeBoot(app=image, names=elf).launch_volume(None)
    VolumeBoot(app=image, names=elf).launch_volume(saved)
