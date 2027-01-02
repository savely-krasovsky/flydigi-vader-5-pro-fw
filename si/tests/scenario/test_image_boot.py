"""Boot the flat file beside the factory application."""

from image_boot import boot


def test_boot(elf, binary, app):
    boot(elf, binary, app)
