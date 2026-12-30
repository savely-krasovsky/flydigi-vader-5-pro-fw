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
    "include_lib/base/list.h": "#include <stdint.h>\n",
    "kernel/tick.h": '#include "base/list.h"\n#include "driver/clock.h"\n',
    "kernel/reset.S": '#include "driver/clock.h"\n',
    "include_lib/driver/clock.h": '#include "base/list.h"\nunsigned clock_rate(void);\n',
    "cpu/br23/clock.c": '#include "driver/clock.h"\n#include "kernel/tick.h"\n',
    "storage/records.h": "",
    "storage/records.c": '#include "storage/records.h"\n#include "driver/clock.h"\n',
    "include_lib/system/connection.h": "const struct Connection *connection(void);\n",
    "system/connection.c": '#include "system/connection.h"\n#include "storage/records.h"\n',
    "apps/gamepad/user.h": "",
    "apps/gamepad/lighting/patterns.h": "",
    "apps/gamepad/link/bus.h": '#include "buttons.h"\n',
    "apps/gamepad/input/reports.h": "",
    "apps/gamepad/profile/report.h": "",
    "apps/gamepad/switch/report.h": "",
    "apps/gamepad/feedback/rumble.h": "",
    "apps/gamepad/include/buttons.h": "#include <stdint.h>\n",
    "apps/gamepad/state/flags.h": "const struct Flags *flags(void);\n",
    "apps/gamepad/state/peers.c": '#include "state/flags.h"\n#include "system/connection.h"\n',
    "apps/gamepad/link/bus.c": '#include "link/bus.h"\n#include "system/connection.h"\n',
    "include_lib/usb/device.h": '#include "system/connection.h"\n',
    "usb/device.c": '#include "usb/device.h"\n#include "usb/usb_state.h"\n',
    "include_lib/usb/usb_state.h": '#include "usb/device.h"\nextern struct Usb usb_state;\n',
    "include_lib/btstack/hci.h": "#include <stdint.h>\n",
    "btstack/hci.c": '#include "btstack/hci.h"\n#include "system/connection.h"\n',
    "apps/gamepad/usb/hid.c": '#include "usb/device.h"\n#include "feedback/rumble.h"\n',
    "apps/gamepad/input/reports.c": '#include "input/reports.h"\n#include "usb/reports.h"\n',
    "apps/gamepad/usb/reports.h": "#include <stdint.h>\n",
    "apps/gamepad/switch/report.c": '#include "switch/report.h"\n#include "input/reports.h"\n',
    "apps/gamepad/profile/report.c": '#include "profile/report.h"\n#include "btstack/hci.h"\n',
    "apps/gamepad/board/br23/board_vader5_pro.c": '#include "driver/clock.h"\n#include "usb/device.h"\n',
    "apps/gamepad/user.c": '#include "switch/report.h"\n#include "profile/report.h"\n',
}


def findings(changes, layers=None):
    with tempfile.TemporaryDirectory() as root:
        for name, text in {**CLEAN, **changes}.items():
            path = Path(root, name) if name.startswith("apps/") else Path(root, "sdk", name)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
        return check_layers.check(root, layers)


def expect(changes, *expected):
    found = findings(changes)
    assert len(found) == len(expected), found
    for line, (start, rule) in zip(found, expected):
        assert line.startswith(start) and rule in line, (line, start, rule)


def check_clean_tree():
    expect({})
    print("A tree that keeps the rules passed")


def check_layer_rules():
    for name, target in (("lib/debug.c", "driver/clock.h"), ("include_lib/base/list.h", "driver/clock.h"),
                         ("kernel/tick.h", "storage/records.h"),
                         ("storage/records.c", "system/connection.h"), ("include_lib/system/connection.h", "apps/gamepad/link/bus.h"),
                         ("include_lib/system/connection.h", "apps/gamepad/feedback/rumble.h"),
                         ("include_lib/system/connection.h", "apps/gamepad/settings/settings.h"),
                         ("btstack/hci.c", "apps/gamepad/state/peers.h"),
                         ("btctrler/radio.c", "apps/gamepad/state/mode_state.h"),
                         ("usb/device.c", "apps/gamepad/state/flags.h"),
                         ("include_lib/btstack/host.h", "apps/gamepad/include/bluetooth_events.h"),
                         ("driver/gpio.h", "apps/gamepad/include/buttons.h"),
                         ("btstack/hci.c", "apps/gamepad/power/battery.h"),
                         ("btstack/hci.c", "apps/gamepad/link/bus.h"), ("btstack/hci.c", "apps/gamepad/input/reports.h"),
                         ("apps/gamepad/input/reports.c", "switch/report.h"),
                         ("apps/gamepad/profile/report.c", "user.h"),
                         ("usb/device.c", "apps/gamepad/link/bus.h"),
                         ("btctrler/controller.c", "apps/gamepad/profile/report.h"),
                         ("cpu/br23/clock.c", "apps/gamepad/board/br23/power.h"),
                         ("btstack/hci.c", "apps/gamepad/bt/task.h"),
                         ("apps/gamepad/usb/hid.c", "input/reports.h"),
                         ("usb/device.c", "apps/gamepad/usb/setup.h")):
        relative = name.removeprefix("include_lib/")
        directory = check_layers.directory_of(relative, check_layers.LAYERS, {relative} if relative != name else ())
        layer = check_layers.layer_of(directory, check_layers.LAYERS)
        expect({name: f'#include <stdint.h>\n#include "{target}"\n'},
               (f"{relative}:2: includes {target}:", f"{layer} includes itself and the layers below"))
    board = "apps/gamepad/board/br23/board_vader5_pro.c"
    expect({"apps/gamepad/user_cfg.h": "", "apps/gamepad/board/br23/power.h": "",
            board: '#include "user_cfg.h"\n#include "power.h"\n'})
    for header in ("user.h", "task_state.h", "bt/task.h"):
        expect({f"apps/gamepad/{header}": "", board: f'#include "{header}"\n'},
               (f"{board}:1:", check_layers.BOARD_RULE))
    # Of the directories of one layer only the kernel and the drivers mix.
    for name, target in (("apps/gamepad/feedback/rumble.c", "lighting/patterns.h"),
                         ("usb/setup.c", "btstack/att.h"), ("btstack/hci.c", "usb/device.h"),
                         ("btctrler/transport.c", "btstack/host_state.h"),
                         ("apps/gamepad/switch/report.c", "profile/report.h")):
        expect({name: f'#include "{target}"\n'},
               (f"{name}:1: includes {target}:", "are of one layer and do not include each other"))
    expect({"apps/gamepad/bt/task.c": '#include "btstack/host_state.h"\n'},
           ("apps/gamepad/bt/task.c:1:", check_layers.API_RULE))
    expect({"btctrler/transport.c": '#include "btstack/hci.h"\n'})
    print("Upward and sideways includes passed")


def check_state():
    expect({"include_lib/cpu/br23/clock_plan.h": "extern unsigned rate;\n",
            "apps/gamepad/board/br23/board_vader5_pro.c": '#include "cpu/br23/clock_plan.h"\n'},
           ("apps/gamepad/board/br23/board_vader5_pro.c:1:", "clock_plan.h shows variables of cpu"))
    reach = {"apps/gamepad/input/reports.c": '#include "usb/usb_state.h"\n'}
    rule = "usb/usb_state.h shows variables of usb"
    expect(reach, ("apps/gamepad/input/reports.c:1: includes usb/usb_state.h:", rule))
    expect({**reach, "include_lib/usb/usb_state.h": "extern const uint8_t *usb_descriptor;\n"},
           ("apps/gamepad/input/reports.c:1: includes usb/usb_state.h:", rule))
    # A header that passes the variables on shows them as well.
    expect({**reach, "include_lib/usb/usb_state.h": '#include "usb/inner.h"\n',
            "include_lib/usb/inner.h": "extern volatile unsigned usb_idle;\n"},
           ("apps/gamepad/input/reports.c:1: includes usb/usb_state.h:", rule))
    # What nobody writes is no state: functions, constants, the addresses of
    # registers and of the linker script.
    expect({**reach, "include_lib/usb/usb_state.h": "extern int usb_read(void *data);\n"
                                        "extern const uint8_t usb_names[4];\n"
                                        "extern Usb *const usb_ports[2];\n"
                                        "extern uint8_t usb_heap_begin[];\n"
                                        "/* extern int usb_old; */\n"})
    print("Variables of other directories passed")


def check_nested_directories():
    layers = {"base": ["lib"], "transport": ["lib/host"], "product": ["app"]}
    changes = {
        "lib/bytes.h": "",
        "lib/host/private/state.h": "extern unsigned pending;\n",
        "lib/host/inner.h": '#include "lib/host/./private//state.h"\n',
        "lib/host/api.c": '#include "lib/host/inner.h"\n#include "lib/bytes.h"\n',
        "lib/bytes.c": '#include "lib/host/api.h"\n',
        "app/main.c": '#include "lib/host/inner.h"\n',
    }
    found = findings(changes, layers)
    assert len(found) == 2, found
    assert any("lib/bytes.c:1:" in line and "transport is above it" in line for line in found)
    assert any("app/main.c:1:" in line and "shows variables of lib/host" in line for line in found)
    print("Nested directories keep separate layers and private state")


def check_parsing():
    # Includes in comments do not count, and the lines after a comment keep their numbers.
    expect({"include_lib/base/list.h": '/* #include "driver/clock.h"\n   more */\n// #include "usb/device.h"\n'
                           '  #  include "apps/gamepad/link/bus.h" /* why */\n'},
           ("base/list.h:4: includes apps/gamepad/link/bus.h:", "link is above it"))
    expect({"kernel/reset.S": '#include "tests/layout.h"\n'},
           ("kernel/reset.S:1: includes tests/layout.h:", "no header on the include path"))
    for directive in ('#include"btstack/host_state.h"', '#include "./btstack/host_state.h"',
                      '#include "btstack//host_state.h" // private'):
        expect({"apps/gamepad/bt/task.c": f'#include <sys/types.h>\n{directive}\n'},
               ("apps/gamepad/bt/task.c:2: includes btstack/host_state.h:", check_layers.API_RULE))
    for path in ("sdk/system/connection.h", "sdk/btstack/hci.h", "../driver/clock.h", "driver/../driver/clock.h"):
        expect({"apps/gamepad/bt/task.c": f'#include "{path}"\n'},
               ("apps/gamepad/bt/task.c:1:", check_layers.PATH_RULE))
    print("Comments, include paths and unknown directories passed")


def check_exports():
    for header in ("version.h", "generic/version.h"):
        expect({f"include_lib/{header}": "#include <stdint.h>\n",
                "apps/gamepad/user.c": f'#include "{header}"\n'})
        expect({f"include_lib/{header}": '#include "user.h"\n'},
               (f"{header}:1:", "gamepad is above it"))
    for name in ("apps/gamepad/user.c", "include_lib/kernel/timer.h"):
        expect({name: '#include "kernel/tick.h"\n'},
               (name.removeprefix("include_lib/") + ":1:", check_layers.API_RULE))
        # In a binary kit the private file is absent altogether.
        expect({name: '#include "driver/spi_regs.h"\n'},
               (name.removeprefix("include_lib/") + ":1:", check_layers.API_RULE))
    expect({"driver/clock.h": "unsigned clock_rate(void);\n"},
           ("driver/clock.h:", "same include path"))
    for path in ("sdk/driver/clock.h", "include_lib/btstack/hci.h", "../private.h",
                 "driver/cpu/br23/asm/spi.h", "system/event.h", "tests/sdk/asm/cpu.h"):
        expect({"apps/gamepad/user.c": f"#include <{path}>\n"},
               ("apps/gamepad/user.c:1:", check_layers.PATH_RULE))
    print("Only public SDK headers cross the application boundary")


def check_application_headers():
    source = "apps/gamepad/user.c"
    for path in ("apps/gamepad/input/reports.h", "apps/other/user.h"):
        expect({source: f'#include "{path}"\n'}, (f"{source}:1:", check_layers.PATH_RULE))
    for path in ("missing.h", "bt/missing.h"):
        expect({source: f'#include "{path}"\n'}, (f"{source}:1:", "no header on the include path"))
    for prefix in ("", "include/", "board/br23/"):
        name = f"apps/gamepad/{prefix}usb/device.h"
        expect({name: ""}, (f"{name}:", "same include path"))
    expect({"apps/gamepad/input/usb/device.h": "",
            "apps/gamepad/input/reports.c": '#include "usb/device.h"\n'},
           ("apps/gamepad/input/usb/device.h:", "shadows include_lib/usb/device.h"))
    expect({"kernel/tick.c": '#include "buttons.h"\n'},
           ("kernel/tick.c:1:", "gamepad interfaces is above it"))
    # A sibling wins over the global application root and propagates private state.
    expect({"apps/gamepad/data.h": "",
            "apps/gamepad/input/data.h": "extern int sample;\n",
            "apps/gamepad/input/wrapper.h": '#include "./data.h"\n',
            source: '#include "input/wrapper.h"\n'},
           (f"{source}:1:", "shows variables of apps/gamepad/input"))
    expect({"apps/gamepad/input/reports.c": '#include "board_config.h"\n',
            "apps/gamepad/board/br23/board_config.h": ""},
           ("apps/gamepad/input/reports.c:1:", "gamepad is above it"))
    print("Application include paths and local headers passed")


def check_jieli_headers():
    board = "apps/gamepad/board/br23/board_vader5_pro.c"
    expect({"cpu/br23/clock_init.c": "#include <asm/clock.h>\n"})
    expect({board: '#include "include/board_config.h"\n', "include/board_config.h": ""},
           (f"{board}:1:", check_layers.API_RULE))
    for name in (board, "cpu/br23/clock.c", "include_lib/driver/clock.h"):
        relative = name.removeprefix("include_lib/")
        for path in ("asm/spi.h", "asm/cpu.h", "generic/typedef.h", "os/os_api.h",
                     "jieli_types.h", "init.h", "syscfg_id.h", "field.h", "typedef.h", "future_vendor.h"):
            expect({name: f'#include "{path}"\n#include <{path}>\n'},
                   (f"{relative}:1:", "no header on the include path"),
                   (f"{relative}:2:", check_layers.PATH_RULE))
    expect({board: '#include "system/generic/typedef.h"\n'}, (f"{board}:1:", check_layers.API_RULE))
    expect({"include_lib/base/jieli.h": '#include "system/generic/typedef.h"\n',
            "include_lib/system/task.h": "#include <stdint.h>\n",
            "include_lib/system/os/os_api.h": "void os_time_dly(int time_tick);\n",
            "kernel/task.c": '#include "system/os/os_api.h"\n',
            "apps/gamepad/user.c": '#include "system/os/os_api.h"\n',
            "storage/router.c": '#include "system/syscfg_id.h"\n',
            "kernel/task_config.c": '#include "system/task.h"\n',
            board: '#include "driver/cpu/br23/asm/spi.h"\n#include "system/init.h"\n',
            "lib/curve.c": '#include <sys/types.h>\n#include "uECC.h"\n'})
    expect({"driver/cpu/br23/asm/spi.h": ""}, ("driver/cpu/br23/asm/spi.h:", "same include path"))
    print("Only the BR23 port uses private JieLi headers")


def check_command_line():
    def finding(*arguments):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            status = check_layers.main(arguments)
        assert status == 1
        lines = output.getvalue().splitlines()
        assert len(lines) == 2
        assert lines[-1] == "check-layers: 1 finding(s)"
        return lines[0]

    with tempfile.TemporaryDirectory() as root:
        Path(root, "sdk/base").mkdir(parents=True)
        Path(root, "sdk/base/list.h").write_text('#include "usb/device.h"\n', encoding="utf-8")
        assert finding(root).startswith("base/list.h:1: includes usb/device.h: ")
        # Only the selected SDK supplies headers or has its own layers checked.
        Path(root, "apps/gamepad").mkdir(parents=True)
        Path(root, "apps/gamepad/user.c").write_text('#include "usb/state.h"\n')
        sdk = Path(root, "other SDK")
        (sdk / "include_lib/usb").mkdir(parents=True)
        (sdk / "include_lib/usb/state.h").write_text("extern int counter;\n")
        assert "usb/state.h shows variables of usb" in finding(root, "--sdk", str(sdk))
        Path(root, "apps/gamepad").rename(Path(root, "apps/vader"))
        result = finding(root, "--sdk", str(sdk), "--app", "apps/vader")
        assert result.startswith("apps/vader/user.c:1: includes usb/state.h:")
    print("Exit status and output of the command passed")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    check_clean_tree()
    check_layer_rules()
    check_state()
    check_nested_directories()
    check_parsing()
    check_exports()
    check_application_headers()
    check_jieli_headers()
    check_command_line()
