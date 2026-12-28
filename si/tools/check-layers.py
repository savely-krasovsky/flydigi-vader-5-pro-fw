"""Check the rules of "Layers" in si/README.md against the #include lines.

    python check-layers.py [directory]    the default is si/

Reads every .c, .h and .S under the directories named in LAYERS and takes each
#include "dir/name.h" as the file's directory reaching for dir. Prints
file:line and the rule for each include that breaks one, and exits with 1 if
there was any. The rules are the tables below; the code only applies them.
"""
import re
import sys
from pathlib import Path

# The layers from the bottom up and the directories of each. A file includes
# from its own directory and from the layers below.
LAYERS = {
    "base": ["base", "sdk"],
    "board": ["kernel", "driver"],
    "devices": ["storage", "feedback", "lighting"],
    "system": ["system"],
    "link": ["link"],
    "transport": ["usb", "bluetooth"],
    "input": ["input"],
    "protocol": ["switch", "profile"],
    "control": ["control"],
}

# The layers whose directories include each other. The kernel and the drivers
# need one another: a driver waits on a semaphore, the tick is a timer.
MUTUAL = ["board"]

LAYER_RULE = "{layer} includes itself and the layers below, {target} is above it"
SIBLING_RULE = "{directory} and {target} are of one layer and do not include each other"
STATE_RULE = "{included} shows variables of {target}; call its functions instead"

# The headers that show variables of their directory and are included from
# others today. Sorted. The list only gets shorter: a header that is not here
# fails the check, and so does an entry that no other directory includes, until
# it is struck out.
SHARED_STATE = [
    "bluetooth/le_config.h",
    "bluetooth/radio_config.h",
    "bluetooth/random_page.h",
    "bluetooth/user_config.h",
    "driver/adc_voltage.h",
    "driver/boot.h",
    "driver/charger.h",
    "driver/clock_lookup.h",
    "driver/clock_plan.h",
    "driver/flash.h",
    "driver/mmu.h",
    "driver/power.h",
    "driver/power_client.h",
    "driver/wakeup.h",
    "kernel/kernel_state.h",
    "kernel/tick.h",
    "lighting/animation.h",
    "lighting/patterns.h",
    "link/board.h",
    "link/bus.h",
    "profile/mapping.h",
    "profile/report.h",
    "system/apps.h",
    "usb/bus.h",
    "usb/endpoint.h",
    "usb/hid.h",
]

INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]+"([^"]+)"', re.MULTILINE)
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.DOTALL)
# A variable that others may write: neither a function nor a constant, nor an
# address that the linker script defines, which is an array without a size.
VARIABLE = re.compile(r"^extern (?!const\b)(?![^;]*\*const )[^;()]*(?<!\[\]);", re.MULTILINE)


def layer_of(directory, layers):
    for layer, directories in layers.items():
        if directory in directories:
            return layer
    return None


def without_comments(text):
    # A comment gives way to its line breaks, so that line numbers hold.
    return COMMENT.sub(lambda found: "\n" * found.group().count("\n"), text)


def includes(text):
    """Yield (line, path) of each quoted include outside a comment."""
    text = without_comments(text)
    for found in INCLUDE.finditer(text):
        yield text.count("\n", 0, found.start(1)) + 1, found.group(1)


def sources(root, layers):
    """The text of each source by its name, in the order of the layers."""
    return {path.relative_to(root).as_posix(): path.read_text(encoding="utf-8", errors="replace")
            for directories in layers.values() for directory in directories
            for path in sorted((root / directory).rglob("*.[chS]"))}


def state_headers(files):
    """The headers that declare a variable or include such a header of their
    own directory."""
    headers = {name: text for name, text in files.items() if name.endswith(".h")}
    found = {name for name, text in headers.items() if VARIABLE.search(without_comments(text))}
    while True:
        more = {name for name, text in headers.items() if name not in found
                and any(included in found and included.split("/")[0] == name.split("/")[0]
                        for _, included in includes(text))}
        if not more:
            return found
        found |= more


def check(root, layers=None, mutual=None, shared_state=None):
    """Return the findings for the tree at root, one line each."""
    layers = LAYERS if layers is None else layers
    mutual = MUTUAL if mutual is None else mutual
    shared_state = SHARED_STATE if shared_state is None else shared_state

    findings = []
    if list(shared_state) != sorted(set(shared_state)):
        findings.append("SHARED_STATE: keep the entries sorted and without repeats")

    order = list(layers)
    files = sources(Path(root), layers)
    state = state_headers(files)
    seen = set()
    for name, text in files.items():
        directory = name.split("/")[0]
        layer = layer_of(directory, layers)
        for line, included in includes(text):
            target = included.split("/")[0]
            where = f"{name}:{line}: includes {included}:"
            if "/" not in included or target == directory:
                # An include without a directory names no layer.
                continue
            target_layer = layer_of(target, layers)
            if target_layer is None:
                findings.append(f"{where} {target} is a directory of no layer")
            elif order.index(target_layer) > order.index(layer):
                findings.append(f"{where} {LAYER_RULE.format(layer=layer, target=target_layer)}")
            elif target_layer == layer and layer not in mutual:
                findings.append(f"{where} "
                                f"{SIBLING_RULE.format(directory=directory, target=target)}")
            elif included in state:
                if included in shared_state:
                    seen.add(included)
                else:
                    findings.append(f"{where} "
                                    f"{STATE_RULE.format(included=included, target=target)}")

    for name in sorted(set(shared_state) - seen):
        findings.append(f"SHARED_STATE: \"{name}\" is not shared any more; strike it out")
    return findings


def main(arguments):
    root = Path(arguments[0]) if arguments else Path(__file__).resolve().parent.parent
    findings = check(root)
    for finding in findings:
        print(finding)
    if findings:
        print(f"check-layers: {len(findings)} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
