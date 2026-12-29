"""Move a source between the two BR23 archives and rebuild without cleaning."""
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def check_archives(si):
    clang = Path(os.environ["PI32_CLANG"]).absolute()
    # Leave OUT, MAKEFLAGS and the installed vendor libraries out of this build.
    subprocess.run(["make", "-s", "libs"], cwd=si, check=True,
                   env={"PATH": os.environ["PATH"], "PI32_CLANG": str(clang)})
    for name in ("btstack", "btctrler"):
        archive = si / "out/liba/br23" / f"{name}.a"
        members = subprocess.check_output([clang.with_name("ar"), "t", archive], text=True)
        expected = sorted(p.stem + ".o" for p in (si / "sdk" / name).glob("*.c"))
        assert members.splitlines() == expected, (archive, members, expected)


def main():
    with tempfile.TemporaryDirectory() as root:
        for name in ("si/Makefile", "si/sdk/Makefile.inc", "tools/toolchain.env"):
            path = Path(root) / name
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, path)
        si = Path(root) / "si"
        sdk = si / "sdk"
        for name in ("btstack/host.c", "btstack/hci.c", "btctrler/radio.c"):
            path = sdk / name
            path.parent.mkdir(exist_ok=True)
            path.write_text(f"int {path.stem};\n")
        check_archives(si)
        (sdk / "btstack/hci.c").rename(sdk / "btctrler/hci.c")
        check_archives(si)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    main()
