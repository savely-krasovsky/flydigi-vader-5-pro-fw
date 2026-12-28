"""Boot the flat file of the image under test."""

from image_boot import boot


def test_boot(elf, binary):
    boot(elf, binary)
