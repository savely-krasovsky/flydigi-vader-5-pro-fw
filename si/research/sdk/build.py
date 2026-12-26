"""Build pinned BR23 HID projects offline, stopping at the LTO link."""

import argparse
import hashlib
import json
import os
import subprocess
import tempfile
from pathlib import Path

DEFAULT = Path(__file__).resolve().parents[3] / "work"
RELEASES = json.loads(Path(__file__).with_name("releases.json").read_text())
ARCHIVES = ("btctrler.a", "btstack.a", "cpu.a", "system.a")


def sha256(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


def export(sdk, tree, commit, modern):
    files = ["apps", "cpu/br23", "include_lib"]
    if not modern:
        files.extend(["Makefile", "rule.mk", "tools/compiler", "tools/platform"])
    with subprocess.Popen(["git", "-C", sdk, "archive", commit, "--", *files],
                          stdout=subprocess.PIPE) as archive:
        subprocess.run(["tar", "-xf", "-", "-C", tree], stdin=archive.stdout, check=True)
        if archive.wait():
            raise RuntimeError(f"Missing SDK revision {commit}")


def enable_assertions(tree, modern):
    """Keep failed assertions in the IRQ lock, independently of debug output."""
    rules = tree / ("apps/hid/board/br23/Makefile" if modern else "tools/platform/Makefile.br23")
    data = rules.read_bytes()
    release = b"-DCONFIG_RELEASE_ENABLE"
    if data.count(release) != 1:
        raise ValueError("Unexpected release configuration")
    rules.write_bytes(data.replace(release, b""))

    # In this example disabling log output also changes the assertion
    # handler to a reset. The board instead leaves interrupts masked.
    setup = tree / "cpu/br23/setup.c"
    code = setup.read_bytes()
    start = code.index(b"void cpu_assert_debug(")
    end = code.index(b"\n}", start)
    if b"local_irq_disable" not in code[start:end]:
        raise ValueError("Unexpected assertion handler")
    handler = b"void cpu_assert_debug()\n{\n    local_irq_disable();\n    while (1);"
    setup.write_bytes(code[:start] + handler + code[end:])


def compile_hid(tree, modern, tools, log, jobs):
    env = dict(os.environ, PATH=f"{tools}/bin:{os.environ['PATH']}")
    make = ["make", "--no-print-directory", f"-j{jobs}"]

    def run(cwd, *args, rules=None):
        subprocess.run([*make, *args], cwd=cwd, env=env, check=True, stdout=log,
                       stderr=subprocess.STDOUT, input=rules)

    if modern:
        board = tree / "apps/hid/board/br23"
        # Only generate the linker script and symbol list. Some releases
        # also run a Windows utility for their device download batch file.
        metadata = [line for line in (board / "Makefile").read_bytes().splitlines()
                    if line.startswith(b"\t") and
                    (b"/sdk_used_list.c " in line or b"/sdk_ld.c " in line)]
        if len(metadata) != 2:
            raise ValueError("Unexpected BR23 pre-build rules")
        rules = b"metadata:\n" + b"\n".join(metadata) + b"\n"
        run(board, f"TOOL_DIR={tools}/bin", "-f", "Makefile", "-f", "-", "metadata", rules=rules)
        run(board, f"TOOL_DIR={tools}/bin", "../../../../cpu/br23/tools/sdk.elf")
    else:
        # cibuild selects a link without the device download step.
        lib = tools / "lib/r3"
        run(tree, "app", "SoC=br23", "APP_CASE=hid", "cibuild=y", f"JL_TOOLS={tools}",
            f"CC={tools}/bin/clang", f"SYS_INCLUDES=-I{tools}/include",
            f"SYS_LIBS={lib}/libm.a {lib}/libc.a {lib}/libcompiler-rt.a")


def build(args, version):
    modern = version.startswith("2.")
    commit = RELEASES[version]
    destination = args.out / version
    destination.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination) as temporary:
        tree = Path(temporary)
        export(args.sdk, tree, commit, modern)
        if args.assertions:
            enable_assertions(tree, modern)
        if not args.debug:
            config = tree / "apps/hid/include/app_config.h"
            lines = config.read_bytes().splitlines(keepends=True)
            filtered = [line for line in lines if not line.startswith(b"#define CONFIG_DEBUG_ENABLE")]
            if len(filtered) != len(lines)-1:
                raise ValueError("Unexpected HID logging configuration")
            config.write_bytes(b"".join(filtered))
        libs = tree / ("cpu/br23/liba" if modern else "include_lib/liba/br23")
        hashes = {name: sha256(libs / name) for name in ARCHIVES}
        tools = args.tools.absolute()
        with (destination / "build.log").open("wb") as log:
            compile_hid(tree, modern, tools, log, args.jobs)
        for name in ("sdk.elf", "sdk.elf.o", "sdk.map", "sdk.elf.resolution.txt"):
            (tree / "cpu/br23/tools" / name).replace(destination / name)
        manifest = dict(version=version, commit=commit, debug=args.debug,
                        assertions=args.assertions, libraries=hashes,
                        clang=sha256(tools / "bin/clang"), plugin=sha256(tools / "bin/LLVMgold.so"))
        (destination / "build.json").write_text(json.dumps(manifest, indent=2) + "\n")
        print(f"{version} linked in {destination}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path, help="local Git clone of Jieli-Tech/fw-AC63_BT_SDK")
    parser.add_argument("--tools", type=Path,
                        default=DEFAULT / "toolchain/jieli-linux-toolchains-20260730.1/pi32v2")
    parser.add_argument("--out", type=Path, default=DEFAULT / "si/sdk")
    parser.add_argument("--debug", action="store_true", help="keep the HID example's logging")
    parser.add_argument("--assertions", action="store_true",
                        help="keep library assertions and use the board's interrupt stop")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--version", action="append", choices=RELEASES)
    options = parser.parse_args()
    options.out = options.out.absolute()
    for release in options.version or RELEASES:
        build(options, release)
