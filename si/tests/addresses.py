"""Addresses and field offsets by name, from the ELF of each image.

A test names what it means, at("controller_memory", "state.mode"), and every
Machine looks that up in the ELF of the image it runs. So the test holds for
an image that places its data elsewhere or gives a struct another field. The
number an Address has by itself is that of the factory image in a comparison
and that of the image under test otherwise.

Makefile.inc writes the types and variables of each ELF beside it as
<name>.layout.json, because reading the debug information takes seconds:

    python tests/addresses.py out/application.elf out/application.layout.json
"""

import json
import os
import re
import sys
from functools import cache, cached_property
from pathlib import Path
from zlib import crc32

from elftools.elf.elffile import ELFFile

SCALARS = {"DW_TAG_base_type", "DW_TAG_enumeration_type"}
QUALIFIERS = {"DW_TAG_const_type", "DW_TAG_volatile_type", "DW_TAG_restrict_type"}
RECORDS = {"DW_TAG_structure_type", "DW_TAG_union_type"}
STEP = re.compile(r"\.?(\w+)|\[(\d+)\]")


class Types:
    """The named types and the variables of an ELF, without its debug format."""

    def __init__(self, elf):
        self.records = {}
        self.variables = {}
        self.seen = {}
        # The linker has already applied the relocations it keeps.
        for unit in elf.get_dwarf_info(relocate_dwarf_sections=False).iter_CUs():
            for entry in unit.get_top_DIE().iter_children():
                name = self.name(entry)
                if name is None:
                    continue
                if entry.tag == "DW_TAG_variable" and "DW_AT_type" in entry.attributes:
                    self.variables.setdefault(name, self.type_of(entry))
                elif entry.tag == "DW_TAG_typedef" or entry.tag in RECORDS:
                    self.describe(entry)

    @staticmethod
    def name(entry):
        name = entry.attributes.get("DW_AT_name")
        return name and name.value.decode()

    def type_of(self, entry):
        if "DW_AT_type" not in entry.attributes:
            return [0]
        return self.describe(entry.get_DIE_from_attribute("DW_AT_type"))

    def describe(self, entry, alias=None):
        """A type as [size], [size, count, element] for an array or
        [size, record name]."""
        key = entry.offset, alias
        if key not in self.seen:
            self.seen[key] = self.read(entry, alias)
        return self.seen[key]

    def read(self, entry, alias):
        size = entry.attributes.get("DW_AT_byte_size")
        size = size.value if size else 0
        if entry.tag in SCALARS:
            return [size]
        if entry.tag == "DW_TAG_pointer_type":
            return [4]
        if entry.tag in QUALIFIERS:
            return self.type_of(entry)
        if entry.tag == "DW_TAG_typedef":
            if "DW_AT_type" not in entry.attributes:
                return [0]
            target = entry.get_DIE_from_attribute("DW_AT_type")
            described = self.describe(target, self.name(entry))
            if target.tag in RECORDS and len(described) == 2:
                self.records.setdefault(self.name(entry), self.records[described[1]])
            return described
        if entry.tag == "DW_TAG_array_type":
            element = self.type_of(entry)
            for bound in reversed(list(entry.iter_children())):
                count = bound.attributes.get("DW_AT_count")
                upper = bound.attributes.get("DW_AT_upper_bound")
                count = count.value if count else upper.value + 1 if upper else 0
                element = [element[0] * count, count, element]
            return element
        if entry.tag in RECORDS and "DW_AT_declaration" not in entry.attributes:
            return self.record(entry, size, self.name(entry) or alias or "")
        return [size]

    def record(self, entry, size, name):
        members = {}
        for member in entry.iter_children():
            if member.tag != "DW_TAG_member":
                continue
            offset = member.attributes.get("DW_AT_data_member_location")
            offset = offset.value if offset else 0
            kind = self.type_of(member)
            if self.name(member):
                members[self.name(member)] = [offset, kind]
            else:  # The members of an anonymous union are those of its parent.
                for inner, (start, described) in self.records[kind[1]]["members"].items():
                    members[inner] = [offset + start, described]
        content = dict(size=size, members=members)
        # Files may give their own private records the same name. A record
        # without a name, or with a taken one, is known by its content too.
        if not name or self.records.get(name, content) != content:
            name += f"<{crc32(json.dumps(content).encode()):08x}>"
        self.records[name] = content
        return [size, name]


class Image:
    """The symbols, types and variables of one ELF."""

    def __init__(self, path):
        self.path = Path(path)
        self.resolved = {}

    @cached_property
    def symbols(self):
        with self.path.open("rb") as stream:
            found = {}
            for symbol in ELFFile(stream).get_section_by_name(".symtab").iter_symbols():
                if symbol.name and symbol["st_shndx"] != "SHN_UNDEF":
                    found[symbol.name] = symbol["st_value"]
            return found

    @cached_property
    def layout(self):
        return json.loads(self.path.with_suffix(".layout.json").read_text())

    def follow(self, kind, path):
        """The offset and the type of what path names within a type."""
        offset = position = 0
        for step in STEP.finditer(path):
            if step.start() != position:
                break
            position = step.end()
            member, index = step.groups()
            if member:
                start, kind = self.layout["records"][kind[1]]["members"][member]
                offset += start
            else:
                if len(kind) != 3 or int(index) >= max(kind[1], 1):
                    raise IndexError(f"{path} is outside its array in {self.path.name}")
                kind = kind[2]
                offset += int(index) * kind[0]
        if position != len(path):
            raise ValueError(f"Not a path of fields: {path}")
        return offset, kind

    def address(self, symbol, path=""):
        """The address of a symbol, or of a field within that variable."""
        key = symbol, path
        if key not in self.resolved:
            if symbol not in self.symbols:
                raise KeyError(f"No symbol {symbol} in {self.path}")
            offset = self.follow(self.layout["variables"][symbol], path)[0] if path else 0
            self.resolved[key] = self.symbols[symbol] + offset
        return self.resolved[key]

    def field(self, name):
        """The offset of "Record.field"."""
        record, _, path = name.partition(".")
        if any(other.startswith(record + "<") for other in self.layout["records"]):
            raise KeyError(f"Several files have a {record} of their own")
        return self.follow([0, record], path)[0]

    def size(self, name):
        """The size of "Record", of "Record.field" or of a variable."""
        record, _, path = name.partition(".")
        records, variables = self.layout["records"], self.layout["variables"]
        kind = [records[record]["size"], record] if record in records else variables[record]
        return self.follow(kind, path)[1][0]


@cache
def image(path):
    return Image(path)


def reference_image():
    """The factory image, with the names that the tag si-reconstruction-v1
    gives to its code and data."""
    return image(os.environ["SI_REFERENCE_ELF"])


def default_image():
    return image(os.environ.get("SI_REFERENCE_ELF") or os.environ["SI_ELF"])


class Address(int):
    """An address that remembers its name. Adding a number keeps the name, and
    a Machine resolves it in its own image."""

    def __new__(cls, symbol, path="", offset=0):
        address = super().__new__(cls, default_image().address(symbol, path) + offset)
        address.symbol, address.path, address.offset = symbol, path, offset
        return address

    def within(self, image):
        return image.address(self.symbol, self.path) + self.offset

    def __add__(self, other):
        if isinstance(other, Address):
            return NotImplemented
        return Address(self.symbol, self.path, self.offset + other)

    __radd__ = __add__

    def __sub__(self, other):
        if isinstance(other, Address):
            return int(self) - int(other)
        return Address(self.symbol, self.path, self.offset - other)

    def __reduce__(self):
        return Address, (self.symbol, self.path, self.offset)

    def __repr__(self):
        name = f"{self.symbol}.{self.path}" if self.path else self.symbol
        return f"<{name}+{self.offset:#x} at {int(self):#x}>"


at = Address


def resolve(address, image):
    """The number that an Address has in this image. Others stay as they are."""
    return address.within(image) if type(address) is Address else address


def field(name):
    """The offset of "Record.field" in a record that the test itself fills."""
    return default_image().field(name)


def size(name):
    """The size of "Record", of "Record.field" or of a variable."""
    return default_image().size(name)


if __name__ == "__main__":
    with open(sys.argv[1], "rb") as source:
        types = Types(ELFFile(source))
    Path(sys.argv[2]).write_text(json.dumps(
        dict(records=types.records, variables=types.variables), separators=(",", ":")))
