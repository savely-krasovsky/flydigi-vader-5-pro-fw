"""Stage the pinned test CPU with PI32v2 issue groups in conditional blocks."""

from hashlib import sha256
from pathlib import Path
from shutil import copytree, ignore_patterns
import sys

import pi32v2_emu

# pskillen/pi32v2-emu at 2b37a8b. Only change our local test copy.
SOURCE = "adb2ea22d5dd76caad6b695fee82de5255d151436f96b43ea22e41231e75d6a2"


def stage(target):
    package = Path(pi32v2_emu.__file__).parent
    source = (package / "emu.c").read_bytes()
    if sha256(source).hexdigest() != SOURCE:
        raise ValueError("Unexpected pi32v2-emu version. Run make venv at the top of the repository")
    # JieLi's assembler counts the two operations of a parallel pair
    # as one step in the then/else lengths, just as in the PC trace.
    start = source.index(b"        int n = (f->flags & F_PAIR)")
    end = source.index(b"        if (c->blk_cnt == 0)", start)
    copytree(package, target.parent, dirs_exist_ok=True,
             ignore=ignore_patterns("__pycache__", "_native", "emu.c"))
    target.write_bytes(source[:start] + b"        --c->blk_cnt;\n" + source[end:])


if __name__ == "__main__":
    stage(Path(sys.argv[1]))
