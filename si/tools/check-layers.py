"""Check the rules of "Layers" in si/README.md against the #include lines.

    python check-layers.py [root] [--sdk directory] [--app apps/dongle]

The application defaults to root/apps/dongle and the SDK to root/sdk.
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
    "board": ["kernel", "cpu", "driver", "include"],
    "storage": ["storage"],
    "system": ["system"],
    "interfaces": ["include_lib"],
    "transport": ["usb", "btstack", "btctrler"],
    "gamepad interfaces": ["apps/dongle/include"],
    "gamepad state": ["apps/dongle/state"],
    "settings": ["apps/dongle/power", "apps/dongle/settings"],
    "outputs": ["apps/dongle/feedback", "apps/dongle/lighting"],
    "USB profile": ["apps/dongle/usb"],
    "link": ["apps/dongle/link"],
    "input": ["apps/dongle/input"],
    "protocol": ["apps/dongle/switch", "apps/dongle/profile"],
    "gamepad": ["apps/dongle"],
}

# The layers whose directories include each other. The kernel and the drivers
# need one another: a driver waits on a semaphore, the tick is a timer.
MUTUAL = ["board"]

LAYER_RULE = "{layer} includes itself and the layers below, {target} is above it"
SIBLING_RULE = "{directory} and {target} are of one layer and do not include each other"
APP = "apps/dongle"
BOARD_RULE = "the board may include gamepad settings but not application tasks"
BLUETOOTH = {"btstack", "btctrler"}
PATH_RULE = "use a quoted path from the application or public SDK include path"
# C11 headers and the POSIX type definitions. A vendor SDK can add arbitrary
# names to the angle-bracket search path, even without a directory prefix.
SYSTEM_HEADERS = set("""
    assert.h complex.h ctype.h errno.h fenv.h float.h inttypes.h iso646.h limits.h
    locale.h math.h setjmp.h signal.h stdalign.h stdarg.h stdatomic.h stdbool.h
    stddef.h stdint.h stdio.h stdlib.h stdnoreturn.h string.h tgmath.h threads.h
    time.h uchar.h wchar.h wctype.h sys/types.h
""".split())
# Only the sources compiled against Soundbox may include its private headers.
SOUNDBOX = {"include/app_config.h", "cpu/br23/driver_api.c", "cpu/br23/clock_boot.c",
            "cpu/br23/charge_event.c", "usb/allocation.c",
            "storage/vm_write.c", "storage/vfs.h", "storage/sd_mount.c"}
# Public BR23 declarations supplied by the vendor SDK.
JIELI_HEADERS = {
    "btctrler/hci_transport.h",
    "driver/cpu/br23/asm/adc_api.h",
    "driver/cpu/br23/asm/br23.h",
    "driver/cpu/br23/asm/charge.h",
    "driver/cpu/br23/asm/clock.h",
    "driver/cpu/br23/asm/crc16.h",
    "driver/cpu/br23/asm/csfr.h",
    "driver/cpu/br23/asm/gpio.h",
    "driver/cpu/br23/asm/power/p33.h",
    "driver/cpu/br23/asm/power_interface.h",
    "driver/cpu/br23/asm/rtc.h",
    "driver/cpu/br23/asm/spi.h",
    "driver/cpu/br23/asm/usb.h",
    "driver/cpu/br23/asm/wdt.h",
    "driver/device/usb/usb_phy.h",
    "system/device/device.h",
    "system/fs/sdfile.h",
    "system/generic/circular_buf.h",
    "system/generic/jiffies.h",
    "system/generic/lbuf.h",
    "system/init.h",
    "system/malloc.h",
    "system/os/FreeRTOS/FreeRTOS.h",
    "system/os/os_api.h",
    "system/syscfg_id.h",
    "system/task.h",
    "system/timer.h",
}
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
        if name.startswith("system/os/") or name in (
                "system/generic/jiffies.h", "system/init.h", "system/malloc.h",
                "system/task.h", "system/timer.h"):
            return "kernel"
        if name == "system/device/device.h":
            return "driver"
        if name in ("system/fs/sdfile.h", "system/syscfg_id.h"):
            return "storage"
        if name.split("/", 1)[0] in BLUETOOTH:
            return "include_lib"
    parent = name.rpartition("/")[0]
    while "/" in parent and layer_of(parent, layers) is None:
        parent = parent.rpartition("/")[0]
    if name in public and layer_of(parent, layers) is None:
        return "include_lib"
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


def sources(root, sdk, layers, app):
    """Walk each tree once, even when its subdirectories have separate rules."""
    trees = {app if directory.startswith(app + "/") or directory == app else directory.split("/")[0]
             for directories in layers.values() for directory in directories}
    files, public, duplicates = {}, set(), set()
    for tree in sorted(trees):
        parent = root if tree == app else sdk
        for path in sorted((parent / tree).rglob("*.[chS]")):
            name = path.relative_to(parent).as_posix()
            if tree == "include_lib":
                if name.startswith("include_lib/jieli/"):
                    continue
                name = name.removeprefix("include_lib/")
                public.add(name)
            if name in files:
                duplicates.add(name)
            if layer_of(directory_of(name, layers, public), layers):
                files[name] = path.read_text(encoding="utf-8", errors="replace")
    for name in JIELI_HEADERS:
        if name in files and name not in public:
            duplicates.add(name)
        public.add(name)
        files.setdefault(name, "")
    return files, public, duplicates


def dependencies(files, public, app, findings):
    """Map the application's -iquote paths to files and reject ambiguous names."""
    headers = {}
    for root in (f"{app}/include/", f"{app}/board/br23/", f"{app}/"):
        for name in files:
            if name.startswith(root) and name.endswith(".h"):
                path = name.removeprefix(root)
                if path in public or path in headers:
                    other = headers.get(path, f"include_lib/{path}")
                    findings.append(f"{name}: {other} has the same include path {path}")
                headers.setdefault(path, name)

    def resolve(name, path):
        # The directory of the including file precedes every -iquote path.
        # The public and private SDK headers live in separate trees.
        local = name.rpartition("/")[0] + "/" + path
        if local in files and (local in public) == (name in public):
            if path in public and path not in headers and name.startswith(app + "/"):
                findings.append(f"{local}: shadows include_lib/{path} in {name}")
            return local
        # Resolve attempted imports of application headers by the SDK as
        # upward dependencies, even though its compiler path excludes them.
        if path not in files or name.startswith(app + "/") and path not in public:
            return headers.get(path, path)
        return path

    return {name: [(line, path, path if angle else resolve(name, path), angle)
                   for line, path, angle in includes(text)]
            for name, text in files.items()}


def state_headers(files, layers, public, edges):
    """The headers that declare a variable or include such a header of their
    own directory."""
    headers = {name: text for name, text in files.items() if name.endswith(".h")}
    found = {name for name, text in headers.items() if VARIABLE.search(without_comments(text))}
    while True:
        more = {name for name in headers if name not in found
                and any(included in found and directory_of(included, layers, public) == directory_of(name, layers, public)
                        for _, _, included, angle in edges[name] if not angle)}
        if not more:
            return found
        found |= more


def check(root, layers=None, mutual=None, *, sdk=None, app=APP):
    """Return the findings for the tree at root, one line each."""
    if layers is None:
        layers = {layer: [directory.replace(APP, app) for directory in directories]
                  for layer, directories in LAYERS.items()}
    board = app + "/board/"
    mutual = MUTUAL if mutual is None else mutual

    findings = []
    order = list(layers)
    root = Path(root)
    files, public, duplicates = sources(root, Path(sdk) if sdk else root / "sdk", layers, app)
    for name in sorted(duplicates):
        findings.append(f"{name}: private header and include_lib/{name} have the same include path")
    edges = dependencies(files, public, app, findings)
    state = state_headers(files, layers, public, edges)
    for name, imports in edges.items():
        directory = directory_of(name, layers, public)
        layer = layer_of(directory, layers)
        for line, path, included, angle in imports:
            target = directory_of(included, layers, public)
            target_layer = layer_of(target, layers)
            where = f"{name}:{line}: includes {path}:"
            if not angle and (name, path) == ("base/jieli.h", "system/generic/typedef.h"):
                continue
            if (path.startswith(("sdk/", "tests/sdk/", "include_lib/", "/"))
                    or ".." in path.split("/") or (angle and path not in SYSTEM_HEADERS and name not in SOUNDBOX)
                    or (name.startswith(app + "/") and path.startswith("apps/"))):
                findings.append(f"{where} {PATH_RULE}")
                continue
            if angle:
                continue
            if (name.startswith(board) and target == app
                    and not included.startswith(board) and included != app + "/user_cfg.h"):
                findings.append(f"{where} {BOARD_RULE}")
            if ((name.startswith(app + "/") or name in public) and not included.startswith(app + "/")
                    and included not in public and target_layer):
                findings.append(f"{where} {API_RULE}")
                continue
            cross = target != directory
            if target_layer and order.index(target_layer) > order.index(layer):
                findings.append(f"{where} {LAYER_RULE.format(layer=layer, target=target_layer)}")
            elif cross and target_layer == layer and layer not in mutual:
                findings.append(f"{where} "
                                f"{SIBLING_RULE.format(directory=directory, target=target)}")
            elif cross and target in BLUETOOTH:
                findings.append(f"{where} {API_RULE}")
            elif cross and included in state:
                findings.append(f"{where} {STATE_RULE.format(included=included, target=target)}")
            elif included not in files and (name, path) != ("lib/curve.c", "uECC.h"):
                findings.append(f"{where} no header on the include path")
    return findings


def main(arguments):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", nargs="?", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--sdk", type=Path)
    parser.add_argument("--app", type=Path, default=Path(APP))
    args = parser.parse_args(arguments)
    if args.app.is_absolute() or ".." in args.app.parts:
        parser.error("--app must be relative to the project's root")
    if args.app != Path(APP) and not (args.root / args.app).is_dir():
        parser.error(f"no application directory at {args.app}")
    if args.sdk and not args.sdk.is_dir():
        parser.error(f"no SDK directory at {args.sdk}")
    findings = check(args.root, sdk=args.sdk, app=args.app.as_posix())
    for finding in findings:
        print(finding)
    if findings:
        print(f"check-layers: {len(findings)} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
