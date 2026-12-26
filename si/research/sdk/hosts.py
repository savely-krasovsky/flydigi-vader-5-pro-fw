"""Compare public BlueKitchen host modules with SI using the PI32v2 compiler."""

import argparse
import hashlib
import json
import struct
import subprocess
import tempfile
from pathlib import Path

from elftools.elf.elffile import ELFFile

from build import DEFAULT, sha256
from compare import SHA256, candidates, extent

REVISIONS = json.loads(Path(__file__).with_suffix(".json").read_text())
UNITS = {"hci_cmds", "hci_cmd", "hci", "l2cap", "l2cap_signaling", "hid_device", "sdp_util",
         "sdp_server", "sdp", "sdp_client", "btstack_util", "utils", "btstack_linked_list",
         "linked_list", "att_db", "att_server"}
CONFIG = """#define ENABLE_CLASSIC
#define ENABLE_BLE
#define HAVE_BLE
#define HAVE_SDP
#define ENABLE_LE_PERIPHERAL
#define ENABLE_LE_CENTRAL
#define HAVE_MALLOC
#define HAVE_EMBEDDED_TIME_MS
#define HCI_ACL_PAYLOAD_SIZE 1021
#define MAX_NR_HCI_CONNECTIONS 2
#define MAX_NR_L2CAP_SERVICES 4
#define MAX_NR_L2CAP_CHANNELS 8
#define MAX_NR_RFCOMM_CHANNELS 0
#define MAX_NR_RFCOMM_MULTIPLEXERS 0
#define MAX_NR_RFCOMM_SERVICES 0
#define MAX_NR_BTSTACK_LINK_KEY_DB_MEMORY_ENTRIES 2
#define MAX_NR_GATT_CLIENTS 2
#define MAX_NR_LE_DEVICE_DB_ENTRIES 2
#define MAX_NR_SM_LOOKUP_ENTRIES 3
"""


def sources(repo, version, tree):
    commit = REVISIONS[version]
    roots = ["src", "include", "ble"]
    files = subprocess.check_output(["git", "-C", repo, "ls-tree", "-r", "--name-only",
                                     commit, "--", *roots], text=True).splitlines()
    selected = [Path(f) for f in files if f.endswith(".c") and Path(f).stem in UNITS]
    headers = [f for f in files if f.endswith(".h")]
    with subprocess.Popen(["git", "-C", repo, "archive", commit, "--", *headers, *selected],
                          stdout=subprocess.PIPE) as archive:
        subprocess.run(["tar", "-xf", "-", "-C", tree], stdin=archive.stdout, check=True)
        if archive.wait():
            raise RuntimeError(f"Cannot export {commit}")
    for name in ("btstack_config.h", "btstack-config.h", "config.h"):
        (tree / name).write_text(CONFIG)
    # Early checkouts generate this from Subversion metadata. Use their
    # major and minor versions with an unspecified revision for the probe.
    minor = {"2013-10-16": 4, "2014-10-16": 8, "2015-08-13": 9}.get(version)
    if minor:
        (tree / "btstack").mkdir()
        (tree / "btstack/version.h").write_text(
            f"#define BTSTACK_MAJOR 0\n#define BTSTACK_MINOR {minor}\n#define BTSTACK_REVISION 0\n")
    return selected


def templates(elf):
    """Resolve the format string in each compiled HCI command descriptor."""
    symbols = elf.get_section_by_name(".symtab")
    for section in elf.iter_sections():
        if not section.name.startswith(".rela.rodata.hci_"):
            continue
        data = elf.get_section(section["sh_info"]).data()
        if len(data) != 8:
            continue
        for relocation in section.iter_relocations():
            if relocation["r_offset"] != 4 or relocation["r_info_type"] != 8:
                continue
            sym = symbols.get_symbol(relocation["r_info_sym"])
            offset = sym["st_value"] + relocation["r_addend"]
            table = elf.get_section(sym["st_shndx"]).data()
            end = table.index(0, offset)
            yield struct.unpack_from("<H", data)[0], table[offset:end].decode("ascii")


def si_templates(app):
    entries = {}
    for address in (0x1E14474, *range(0x1E146E4, 0x1E1481C, 8)):
        opcode, pointer = struct.unpack_from("<HxxI", app, address-0x1E000C0)
        start = pointer - 0x1E000C0
        entries[opcode] = app[start:app.index(0, start)].decode("ascii")
    return entries


def compare(args, version, app):
    destination = args.out / version
    destination.mkdir(parents=True, exist_ok=True)
    clang = args.tools / "bin/clang"
    matches, descriptors = [], {}
    with tempfile.TemporaryDirectory(dir=destination) as folder:
        tree = Path(folder)
        units = sources(args.repo, version, tree)
        flags = ["-target", "pi32v2", "-mcpu=r3", "-O" + args.opt, "-std=gnu11",
                 "-ffunction-sections", "-fdata-sections", "-isystem", args.tools / "include",
                 "-I", tree, "-I", tree / "include", "-I", tree / "src", "-I", tree / "ble"]
        with (destination / "build.log").open("wb") as log:
            for unit in units:
                obj = tree / "probe.o"
                subprocess.run([clang, *flags, "-c", tree / unit, "-o", obj], check=True,
                               stderr=log)
                with obj.open("rb") as f:
                    elf = ELFFile(f)
                    matches.extend(dict(row, unit=str(unit)) for row in candidates(elf, app))
                    if unit.stem in ("hci_cmd", "hci_cmds"):
                        descriptors.update(templates(elf))
    if not descriptors:
        raise ValueError(f"Missing HCI descriptors in {version}")
    si = si_templates(app)
    compared = {f"{k:04x}": dict(si=si[k], upstream=descriptors.get(k)) for k in si}
    same = sum(row["si"] == row["upstream"] for row in compared.values())
    shared = sum(row["upstream"] is not None for row in compared.values())
    report = dict(commit=REVISIONS[version], compiler=sha256(clang), opt=args.opt,
                  modules=list(map(str, units)), commands=compared, matches=matches)
    (destination / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"{version:12} {len(units):4} {shared:6} {same:6} {len(matches):6} "
          f"{extent(matches):6}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path)
    parser.add_argument("--tools", type=Path,
                        default=DEFAULT / "toolchain/jieli-linux-toolchains-20260730.1/pi32v2")
    parser.add_argument("--ref", type=Path, default=DEFAULT / "si/app.bin")
    parser.add_argument("--out", type=Path, default=DEFAULT / "si/hosts")
    parser.add_argument("--opt", choices=("s", "z", "2"), default="z")
    parser.add_argument("--version", action="append", choices=REVISIONS)
    options = parser.parse_args()
    reference = options.ref.read_bytes()
    if hashlib.sha256(reference).hexdigest() != SHA256:
        parser.error("Expected SI 3.6.0.5")
    print("Revision      Mods Shared Format   Fns  Bytes")
    for revision in options.version or REVISIONS:
        compare(options, revision, reference)
