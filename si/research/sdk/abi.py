"""Check controller layouts and kernel configuration in unmodified AC63 archives."""

import argparse
import re
import subprocess
import tempfile
from pathlib import Path

from build import DEFAULT, RELEASES

HISTORY = "fdc018de81629e21e594d677cf05f87d288be0f0"
CLASSIC = (("bredr_tx_bulk", "len"), ("bredr_rx_bulk", "entry"),
           ("lmp_connection", "link"), ("link_connection", "frame"))
RADIO = (("ble_hw", "ble4_hw"), ("ble4_hw", "tx_head"), ("ble4_hw", "tx_octets"),
         ("ble_handler", "tx_probe_handler"), ("ble_tx", "len"))
LINK = (("le_link", "entry"), ("le_link", "handle"), ("le_link", "acl_packet_head"),
        ("link_layer_handle", "le_links"))


def metadata(text, fields, strict=True):
    records = dict(re.findall(r"^(!\d+) = (.+)$", text, re.MULTILINE))

    def attribute(record, name, default=None):
        match = re.search(r'\b' + name + r': "?([^",)]+)', record)
        return match[1] if match else default

    def byte(value):
        if value is None or int(value) % 8:
            raise ValueError(f"Expected a whole byte count, got {value} bits")
        return int(value) // 8

    for structure, member in fields:
        definitions = set()
        for record in records.values():
            if ("DICompositeType(tag: DW_TAG_structure_type" not in record or
                    attribute(record, "name") != structure):
                continue
            members = records.get(attribute(record, "elements"), "")
            for index in re.findall(r"!\d+", members):
                field = records[index]
                if attribute(field, "name") == member:
                    definitions.add((byte(attribute(record, "size")),
                                     byte(attribute(field, "offset", 0))))
        if not definitions and not strict:
            yield None
            continue
        if len(definitions) != 1:
            raise ValueError(f"Missing or ambiguous {structure}.{member} in debug metadata")
        yield definitions.pop()


def modules(repo, tools, blob, names):
    """Decode only named members, keeping the vendor archive out of the tree."""
    with tempfile.TemporaryDirectory() as directory:
        archive = Path(directory) / "library.a"
        with archive.open("wb") as dest:
            subprocess.run(["git", "-C", repo, "cat-file", "blob", blob],
                           stdout=dest, check=True)
        ar = tools / "bin/ar"
        members = subprocess.check_output([ar, "t", archive], text=True).splitlines()
        for module in names:
            member = next((m for m in members if m in (module+".o", module+".c.o")), None)
            if member is None:
                yield None
                continue
            # Some archives repeat the same member name. Select the first
            # occurrence, as the archive lookup does for a single root.
            content = subprocess.check_output([ar, "p", archive, member])
            ir = subprocess.check_output([tools / "bin/clang", "-target", "pi32v2", "-mcpu=r3",
                                          "-S", "-emit-llvm", "-x", "ir", "-", "-o", "-"],
                                         input=content)
            yield ir.decode()


def inspect(repo, tools, blob, groups, strict=True):
    sources = modules(repo, tools, blob, [module for module, _ in groups])
    for (module, fields), ir in zip(groups, sources):
        if ir is None:
            if strict:
                raise ValueError(f"No {module} in {blob}")
            yield from [None] * len(fields)
        else:
            yield from metadata(ir, fields, strict)


def archive_history(repo, name):
    entries = subprocess.check_output(
        ["git", "-C", repo, "rev-list", "--objects", HISTORY], text=True)
    for entry in entries.splitlines():
        if entry.endswith("/" + name):
            blob, path = entry.split(" ", 1)
            yield path, blob


def inventory(repo):
    for _, blob in archive_history(repo, "btctrler.a"):
        yield blob


def tree_archives(repo, revision, name="btctrler.a"):
    """Find archives in a single tree, including SDKs under a subdirectory."""
    listing = subprocess.check_output(["git", "-C", repo, "ls-tree", "-rz", revision])
    seen = set()
    for entry in listing.split(b"\0"):
        if not entry.endswith(b"/" + name.encode()):
            continue
        meta, path = entry.split(b"\t", 1)
        _, kind, blob = meta.split()
        if kind == b"blob" and blob not in seen:
            seen.add(blob)
            yield path.decode(), blob.decode()
    if not seen:
        raise ValueError(f"No {name} archive in {revision}")


def show(label, values):
    print(label, *("-" if v is None else f"{v[0]}/{v[1]}" for v in values), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("--tools", type=Path,
                        default=DEFAULT / "toolchain/jieli-linux-toolchains-20260730.1/pi32v2")
    parser.add_argument("--le", action="store_true", help="show radio and link layer metadata")
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--history", action="store_true",
                        help="inspect every distinct AC63 controller blob across targets")
    source.add_argument("--tree", metavar="REVISION", help="inspect a revision of another SDK")
    args = parser.parse_args()
    groups = [("RF_ble", RADIO), ("link_layer", LINK)] if args.le else [("lmp", CLASSIC)]
    print("Path Blob" if args.tree else "Blob" if args.history else "Release",
          *(f"{s}/{m}" for _, group in groups for s, m in group))
    if args.tree:
        for path, blob in tree_archives(args.sdk, args.tree):
            show(f"{path} {blob}", inspect(args.sdk, args.tools, blob, groups, strict=False))
    elif args.history:
        for blob in inventory(args.sdk):
            show(blob, inspect(args.sdk, args.tools, blob, groups, strict=False))
    else:
        for release, commit in RELEASES.items():
            folder = "cpu/br23/liba" if release.startswith("2.") else "include_lib/liba/br23"
            show(release, inspect(args.sdk, args.tools, f"{commit}:{folder}/btctrler.a", groups))
