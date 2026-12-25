"""Check the public PASS262 evidence and inventory the individual ELF objects."""

import argparse
import hashlib
import json
import os
import shlex
import subprocess
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from elftools.elf.elffile import ELFFile

from link_pass262 import replay

HERE = Path(__file__).resolve().parent
LEDGER = HERE / "evidence-direct-pass262.json"
HOST = {"link_intervals_model.c", "link_schedule_model.c", "link_lifecycle_model.c",
        "hid_model_shim.c"}
APP_SIZE = 217948
APP_SHA256 = "a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c"


def check(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def audit(app, ledger):
    check(len(app) == APP_SIZE and hashlib.sha256(app).hexdigest() == APP_SHA256,
          "Expected the separate SI 3.6.0.5 app.bin, not the UFW container")
    rows = ledger["rows"]
    end = total = published = count = 0
    for row in sorted(rows, key=lambda r: r["app_offset"]):
        start, size = row["app_offset"], row["body_bytes"]
        check(start >= end and size > 0 and start + size <= len(app),
              f"Invalid or overlapping extent at {start:#x}")
        end = start + size
        check(row["decoded_bytes"] == size and hashlib.sha256(app[start:end]).hexdigest()
              == row["body_sha256"], f"Wrong extent or digest at {start:#x}")
        total += size
        if row["source"]:
            path = HERE / row["source"]
            check(row["symbol"] and digest(path) == row["source_sha256"],
                  f"Changed research source {path}")
            count += 1
            published += size
    check((len(rows), total, count, published) == (565, 21902, 92, 3702),
          "Unexpected PASS262 extent counts")
    print(f"Reference hashes verified for {len(rows)} disjoint ranges ({total} bytes)")
    print(f"{count} ranges ({published} bytes) name a published source with matching hash")


def experiments(flags):
    # Preserve each historical command, including the three EP0 switch variants.
    for line in (HERE / "maintainable/compile.sh").read_text().splitlines():
        if line.startswith('"$PI32_CLANG" '):
            args = shlex.split(line)
            src = Path("maintainable") / args[args.index("-c") + 1]
            yield src, args[1:args.index("-c")], "maintainable"
    for src in sorted((HERE / "typed").rglob("*.c")):
        host = src.name in HOST
        yield src.relative_to(HERE), ["-std=c11"] if host else flags, "host" if host else "typed"
    for src, extra in json.loads((HERE / "direct/compile-flags.json").read_text()).items():
        yield Path(src), flags + extra, "direct"


def compile_units(out, toolchain):
    compiler = Path(os.environ["PI32_CLANG"]).absolute()
    check(digest(compiler) == toolchain["compiler_sha256"], "Expected JieLi 20260730.1")
    host_cc = shlex.split(os.environ.get("CC", "cc"))
    units = list(experiments(toolchain["flags"]))

    def build(unit):
        src, flags, kind = unit
        obj = out / src.with_suffix(".o")
        obj.parent.mkdir(parents=True, exist_ok=True)
        command = host_cc if kind == "host" else [compiler]
        subprocess.run([*command, *flags, "-I", HERE / "typed/include", "-c", HERE / src,
                        "-o", obj], check=True)
        return src, obj, kind

    with ThreadPoolExecutor(max_workers=4) as pool:
        return list(pool.map(build, units))


def inventory(objects):
    providers = defaultdict(list)
    users = defaultdict(list)
    counts = Counter()
    for src, obj, kind in objects:
        counts[kind] += 1
        if kind == "host":
            continue
        with obj.open("rb") as stream:
            symbols = ELFFile(stream).get_section_by_name(".symtab")
            for symbol in symbols.iter_symbols():
                if symbol["st_info"]["bind"] != "STB_GLOBAL":
                    continue
                group = users if symbol["st_shndx"] == "SHN_UNDEF" else providers
                group[symbol.name].append(str(src))
    duplicates = {k: v for k, v in providers.items() if len(v) > 1}
    missing = {k: v for k, v in users.items() if k not in providers}
    print("Compiled separately:", dict(counts))
    print(f"{len(providers)} defined global names, {len(duplicates)} with multiple providers,"
          f" {len(missing)} unresolved names across all target variants")
    return {"compiled": counts, "duplicates": duplicates, "missing": missing}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("--out", type=Path, default=HERE.parent / "out/research")
    args = parser.parse_args()
    ledger = json.loads(LEDGER.read_text())
    app = args.app.read_bytes()
    audit(app, ledger)
    objects = compile_units(args.out, ledger["toolchain"])
    report = inventory(objects)
    path = args.out / "inventory.json"
    path.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
    print(f"Inventory: {path}")
    linker = Path(os.environ["PI32_CLANG"]).absolute().with_name("ld")
    replay(ledger, objects, linker, args.out / "linked", app)


if __name__ == "__main__":
    main()
