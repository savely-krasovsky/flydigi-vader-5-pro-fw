"""Check the rules of "Layers" in si/README.md against the #include lines.

    python check-layers.py [root] [--sdk directory]

The application tree is root/apps and the SDK defaults to root/sdk.
Paths in diagnostics match the names used in includes.

Reads every .c, .h and .S under the directories named in LAYERS and assigns
each file to the closest parent directory in the table. Prints
file:line and the rule for each include that breaks one, and exits with 1 if
there was any. The rules are the tables below; the code only applies them.
"""
import argparse
import re
import sys
from pathlib import Path, PurePosixPath

# The layers from the bottom up and the directories of each. A file includes
# from its own directory and from the layers below.
LAYERS = {
    "base": ["base", "lib"],
    "board": ["kernel", "cpu", "driver"],
    "storage": ["storage"],
    "system": ["system"],
    "interfaces": ["include_lib"],
    "transport": ["usb", "btstack", "btctrler"],
    "gamepad interfaces": ["apps/gamepad/include"],
    "gamepad state": ["apps/gamepad/state"],
    "settings": ["apps/gamepad/power", "apps/gamepad/settings"],
    "outputs": ["apps/gamepad/feedback", "apps/gamepad/lighting"],
    "USB profile": ["apps/gamepad/usb"],
    "link": ["apps/gamepad/link"],
    "input": ["apps/gamepad/input"],
    "protocol": ["apps/gamepad/switch", "apps/gamepad/profile"],
    "gamepad": ["apps/gamepad"],
}

# The layers whose directories include each other. The kernel and the drivers
# need one another: a driver waits on a semaphore, the tick is a timer.
MUTUAL = ["board"]

LAYER_RULE = "{layer} includes itself and the layers below, {target} is above it"
SIBLING_RULE = "{directory} and {target} are of one layer and do not include each other"
BOARD = "apps/gamepad/board/"
BOARD_RULE = "the board may include gamepad settings but not application tasks"
BLUETOOTH = {"btstack", "btctrler"}
PATH_RULE = "use a quoted path from the application or public SDK include path"
JIELI_RULE = "only the adapters in compat may include JieLi headers directly"
API_RULE = "only headers in include_lib are public"
STATE_RULE = "{included} shows variables of {target}; call its functions instead"

INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*(?:"([^"\n]+)"|<([^>\n]+)>)', re.MULTILINE)
STRING_OR_COMMENT = re.compile(r'("(?:[^"\\\n]|\\.)*")|/\*.*?\*/|//[^\n]*', re.DOTALL)
# A variable that others may write: neither a function nor a constant, nor an
# address that the linker script defines, which is an array without a size. A
# pointer to a constant is a variable.
VARIABLE = re.compile(r"^extern (?!const\b[^;*]*;)(?![^;]*\*const )[^;()]*(?<!\[\]);", re.MULTILINE)


def layer_of(directory, layers):
    for layer, directories in layers.items():
        if directory in directories:
            return layer
    return None


def directory_of(name, layers, public=()):
    """The nearest named directory owns a file, including its private state."""
    # JieLi declares kernel initcalls and tasks under system. The two Bluetooth
    # libraries share their interfaces but keep their own private headers.
    if name in public:
        if name in ("system/init.h", "system/os/os_api.h", "system/task.h"):
            return "kernel"
        if name == "system/syscfg_id.h":
            return "storage"
        if name.split("/", 1)[0] in BLUETOOTH:
            return "include_lib"
    parent = name.rpartition("/")[0]
    while "/" in parent and layer_of(parent, layers) is None:
        parent = parent.rpartition("/")[0]
    return parent


def without_comments(text):
    # Keep // inside a quoted path and the line breaks of a comment.
    return STRING_OR_COMMENT.sub(lambda found: found[1] or "\n" * found[0].count("\n"), text)


def includes(text):
    """Keep the delimiter. Angle brackets skip the public -iquote paths."""
    text = without_comments(text)
    for found in INCLUDE.finditer(text):
        name = str(PurePosixPath(found[1] or found[2]))
        yield text.count("\n", 0, found.start()) + 1, name, bool(found[2])


def sources(root, sdk, layers):
    """Walk each tree once, even when its subdirectories have separate rules."""
    trees = {directory.split("/")[0] for directories in layers.values() for directory in directories}
    files, public, duplicates = {}, set(), set()
    for tree in sorted(trees):
        parent = root if tree == "apps" else sdk
        for path in sorted((parent / tree).rglob("*.[chS]")):
            name = path.relative_to(parent).as_posix()
            if tree == "include_lib":
                name = name.removeprefix("include_lib/")
                public.add(name)
            if name in files:
                duplicates.add(name)
            if layer_of(directory_of(name, layers, public), layers):
                files[name] = path.read_text(encoding="utf-8", errors="replace")
    return files, public, duplicates


def state_headers(files, layers, public):
    """The headers that declare a variable or include such a header of their
    own directory."""
    headers = {name: text for name, text in files.items() if name.endswith(".h")}
    found = {name for name, text in headers.items() if VARIABLE.search(without_comments(text))}
    while True:
        more = {name for name, text in headers.items() if name not in found
                and any(included in found and directory_of(included, layers, public) == directory_of(name, layers, public)
                        for _, included, _ in includes(text))}
        if not more:
            return found
        found |= more


def check(root, layers=None, mutual=None, *, sdk=None):
    """Return the findings for the tree at root, one line each."""
    layers = LAYERS if layers is None else layers
    mutual = MUTUAL if mutual is None else mutual

    findings = []
    order = list(layers)
    root = Path(root)
    files, public, duplicates = sources(root, Path(sdk) if sdk else root / "sdk", layers)
    for name in sorted(duplicates):
        findings.append(f"{name}: private header and include_lib/{name} have the same include path")
    state = state_headers(files, layers, public)
    for name, text in files.items():
        directory = directory_of(name, layers, public)
        layer = layer_of(directory, layers)
        for line, included, angle in includes(text):
            target = directory_of(included, layers, public)
            target_layer = layer_of(target, layers)
            where = f"{name}:{line}: includes {included}:"
            # With a JieLi SDK these paths can skip the public SI declarations.
            if (included.startswith(("asm/", "generic/", "os/"))
                    or included in ("jieli_types.h", "init.h", "syscfg_id.h")):
                findings.append(f"{where} {JIELI_RULE}")
                continue
            if (included.startswith(("sdk/", "compat/", "include_lib/", "/"))
                    or ".." in included.split("/") or (angle and target_layer)):
                findings.append(f"{where} {PATH_RULE}")
                continue
            if angle:
                continue
            if (name.startswith(BOARD) and target == "apps/gamepad"
                    and not included.startswith(BOARD) and included != "apps/gamepad/user_cfg.h"):
                findings.append(f"{where} {BOARD_RULE}")
            if ((name.startswith("apps/") or name in public) and not included.startswith("apps/")
                    and included not in public and target_layer):
                findings.append(f"{where} {API_RULE}")
                continue
            if "/" not in included or target == directory:
                # An include without a directory names no layer.
                continue
            if target_layer is None:
                findings.append(f"{where} {target} is a directory of no layer")
            elif order.index(target_layer) > order.index(layer):
                findings.append(f"{where} {LAYER_RULE.format(layer=layer, target=target_layer)}")
            elif target_layer == layer and layer not in mutual:
                findings.append(f"{where} "
                                f"{SIBLING_RULE.format(directory=directory, target=target)}")
            elif target in BLUETOOTH:
                findings.append(f"{where} {API_RULE}")
            elif included in state:
                findings.append(f"{where} {STATE_RULE.format(included=included, target=target)}")
    return findings


def main(arguments):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", nargs="?", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--sdk", type=Path)
    args = parser.parse_args(arguments)
    if args.sdk and not args.sdk.is_dir():
        parser.error(f"no SDK directory at {args.sdk}")
    findings = check(args.root, sdk=args.sdk)
    for finding in findings:
        print(finding)
    if findings:
        print(f"check-layers: {len(findings)} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
