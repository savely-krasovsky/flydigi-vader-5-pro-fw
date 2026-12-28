"""Translate factory pointers to where their targets are in this image."""

from struct import pack_into, unpack_from
from typing import NamedTuple

ALIAS, RAM_SIZE = 0x2000000, 0x30000


def physical(address):
    return address - ALIAS if ALIAS <= address < ALIAS + RAM_SIZE else address


class LinkedAddress(NamedTuple):
    """Where an object is in the factory image and in this one."""

    original: int
    linked: int


class PointerBindings:
    """Expected relocated words, indexed by field and by factory target."""

    def __init__(self):
        self.fields = {}

    def bind(self, field, original, linked):
        choices = self.fields.setdefault(physical(field), {})
        if choices.setdefault(original, linked) != linked:
            raise ValueError(f"Conflicting pointer at {field:#x} for {original:#x}")

    def expected(self, start, data):
        if not self.fields:
            return data
        start = physical(start)
        translated = None
        for field, choices in self.fields.items():
            offset = field - start
            if 0 <= offset <= len(data) - 4:
                target, = unpack_from("<I", data, offset)
                if target in choices:
                    if translated is None:
                        translated = bytearray(data)
                    pack_into("<I", translated, offset, choices[target])
        return data if translated is None else bytes(translated)


def moved_pointers(start, before, after, moved):
    """What the factory image left at start, with each pointer to state that
    has moved translated where this image holds that very translation."""
    translated = bytearray(before)
    for offset in range(-start % 4, len(before) - 3, 4):
        target, = unpack_from("<I", before, offset)
        found, = unpack_from("<I", after, offset)
        if target != found and moved(target) == found:
            pack_into("<I", translated, offset, found)
    return bytes(translated)
