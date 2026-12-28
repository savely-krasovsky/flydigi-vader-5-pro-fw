"""Run check-layers.py over made-up trees, one for each of its rules."""
import contextlib
import importlib.util
import io
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("check_layers", HERE / "check-layers.py")
check_layers = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check_layers)

# A tree that keeps every rule. Each case adds to it or changes a file.
CLEAN = {
    "base/list.h": "#include <stdint.h>\n",
    "kernel/tick.h": '#include "base/list.h"\n#include "driver/clock.h"\n',
    "kernel/reset.S": '#include "driver/clock.h"\n',
    "driver/clock.h": '#include "base/list.h"\nunsigned clock_rate(void);\n',
    "driver/clock.c": '#include "driver/clock.h"\n#include "kernel/tick.h"\n',
    "storage/records.c": '#include "storage/records.h"\n#include "driver/clock.h"\n',
    "system/flags.h": "const struct Flags *flags(void);\n",
    "system/flags.c": '#include "system/flags.h"\n#include "storage/records.h"\n',
    "link/bus.c": '#include "link/bus.h"\n#include "system/flags.h"\n',
    "usb/device.h": '#include "system/flags.h"\n',
    "usb/device.c": '#include "usb/device.h"\n#include "usb/usb_state.h"\n',
    "usb/usb_state.h": '#include "usb/device.h"\nextern struct Usb usb_state;\n',
    "bluetooth/hci.c": '#include "bluetooth/hci.h"\n#include "link/bus.h"\n',
    "input/reports.c": '#include "input/reports.h"\n#include "usb/device.h"\n',
    "switch/report.c": '#include "switch/report.h"\n#include "input/reports.h"\n',
    "profile/report.c": '#include "profile/report.h"\n#include "bluetooth/hci.h"\n',
    "control/user.c": '#include "switch/report.h"\n#include "profile/report.h"\n',
}


def findings(changes, shared_state=()):
    with tempfile.TemporaryDirectory() as root:
        for name, text in {**CLEAN, **changes}.items():
            path = Path(root, name)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
        return check_layers.check(root, shared_state=list(shared_state))


def expect(changes, *expected, **lists):
    found = findings(changes, **lists)
    assert len(found) == len(expected), found
    for line, (start, rule) in zip(found, expected):
        assert line.startswith(start) and rule in line, (line, start, rule)


def check_clean_tree():
    expect({})
    print("A tree that keeps the rules passed")


def check_layer_rules():
    for name, target in (("base/list.h", "driver/clock.h"), ("kernel/tick.h", "storage/records.h"),
                         ("storage/records.c", "system/flags.h"), ("system/flags.h", "link/bus.h"),
                         ("link/bus.c", "usb/device.h"), ("bluetooth/hci.c", "input/reports.h"),
                         ("input/reports.c", "switch/report.h"),
                         ("profile/report.c", "control/user.h")):
        layer = check_layers.layer_of(name.split("/")[0], check_layers.LAYERS)
        expect({name: f'#include <stdint.h>\n#include "{target}"\n'},
               (f"{name}:2: includes {target}:", f"{layer} includes itself and the layers below"))
    # Of the directories of one layer only the kernel and the drivers mix.
    for name, target in (("storage/records.c", "lighting/patterns.h"),
                         ("usb/device.h", "bluetooth/hci.h"), ("bluetooth/hci.c", "usb/device.h"),
                         ("switch/report.c", "profile/report.h")):
        expect({name: f'#include "{target}"\n'},
               (f"{name}:1: includes {target}:", "are of one layer and do not include each other"))
    print("Upward and sideways includes passed")


def check_state():
    reach = {"input/reports.c": '#include "usb/usb_state.h"\n'}
    rule = "usb/usb_state.h shows variables of usb"
    expect(reach, ("input/reports.c:1: includes usb/usb_state.h:", rule))
    expect(reach, shared_state=["usb/usb_state.h"])
    # A header that passes the variables on shows them as well.
    expect({**reach, "usb/usb_state.h": '#include "usb/inner.h"\n',
            "usb/inner.h": "extern volatile unsigned usb_idle;\n"},
           ("input/reports.c:1: includes usb/usb_state.h:", rule))
    # What nobody writes is no state: functions, constants, the addresses of
    # registers and of the linker script.
    expect({**reach, "usb/usb_state.h": "extern int usb_read(void *data);\n"
                                        "extern const uint8_t usb_names[4];\n"
                                        "extern Usb *const usb_ports[2];\n"
                                        "extern uint8_t usb_heap_begin[];\n"
                                        "/* extern int usb_old; */\n"})
    expect({}, ("SHARED_STATE:", '"usb/usb_state.h" is not shared any more; strike it out'),
           shared_state=["usb/usb_state.h"])
    expect(reach, ("SHARED_STATE:", "sorted"), shared_state=["usb/usb_state.h"] * 2)
    print("Variables of other directories passed")


def check_parsing():
    # Includes in comments do not count, and the lines after a comment keep their numbers.
    expect({"base/list.h": '/* #include "driver/clock.h"\n   more */\n// #include "usb/device.h"\n'
                           '  #  include "link/bus.h" /* why */\n'},
           ("base/list.h:4: includes link/bus.h:", "link is above it"))
    expect({"kernel/reset.S": '#include "tests/layout.h"\n'},
           ("kernel/reset.S:1: includes tests/layout.h:", "tests is a directory of no layer"))
    print("Comments and unknown directories passed")


def check_command_line():
    with tempfile.TemporaryDirectory() as root:
        Path(root, "base").mkdir()
        Path(root, "base/list.h").write_text('#include "usb/device.h"\n', encoding="utf-8")
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            status = check_layers.main([root])
        # None of the real tree's files exist here, so every entry is stale.
        assert status == 1
        lines = output.getvalue().splitlines()
        assert len(lines) == len(check_layers.SHARED_STATE) + 2
        assert lines[0].startswith("base/list.h:1: includes usb/device.h: ")
        assert lines[-1] == f"check-layers: {len(lines) - 1} finding(s)"
    print("Exit status and output of the command passed")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    check_clean_tree()
    check_layer_rules()
    check_state()
    check_parsing()
    check_command_line()
