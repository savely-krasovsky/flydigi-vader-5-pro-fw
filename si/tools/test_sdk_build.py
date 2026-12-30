"""Exercise the BR23 archive rules and board checks on isolated copies of the installed headers."""
import hashlib
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PLATFORM = Path(os.environ.get("SI_PLATFORM", ROOT / "si/sdk"))
SOUNDBOX = Path(os.environ["SI_SOUNDBOX"])


def copy_headers(kit):
    shutil.copytree(SOUNDBOX / "include_lib", kit / "include_lib",
                    ignore=shutil.ignore_patterns("liba", "*.a"))


def check_local_settings(root, env):
    if not (ROOT / "Makefile").is_file():
        return  # Standalone SI checkout.
    shutil.copyfile(ROOT / "Makefile", root / "Makefile")
    (root / "local.mk").write_text("SDK_ROOT := kit\nSDK_HEADERS_ONLY := 1\nREF_TOOLS := reference\n"
                                   "APP_CASE := sample\nAPP := apps/demo\n")
    # Print what the top-level Makefile passes to SI without compiling a second image.
    command = subprocess.check_output(["make", "-s", "TARGET=si", "MAKE=echo"], cwd=root, env=env, text=True)
    expected = {f"SDK_ROOT={root}/kit", "SDK_HEADERS_ONLY=1", f"REF_TOOLS={root}/reference",
                "APP_CASE=sample", "APP=apps/demo"}
    assert expected.issubset(command.split()), command


def check_archives(si, env):
    subprocess.run(["make", "-s", "libs"], cwd=si, check=True, env=env)
    ar = Path(env["PI32_CLANG"]).with_name("ar")
    for name in ("btstack", "btctrler"):
        archive = si / "out/liba/br23" / f"{name}.a"
        members = subprocess.check_output([ar, "t", archive], text=True, env=env)
        expected = sorted(p.stem + ".o" for p in (si / "sdk" / name).glob("*.c"))
        assert members.splitlines() == expected, (archive, members, expected)
        # A different application supplies its own command table and H4 transport.
        symbols = subprocess.check_output([ar.with_name("nm"), "-g", "--defined-only", archive],
                                          text=True, env=env)
        defined = {line.split()[-1] for line in symbols.splitlines() if line.strip()}
        assert not defined.intersection({"hci_commands", "create_connection", "h4_write", "host_task"})


def check_tool_changes(si, env):
    # make -q returns 0 for an up-to-date target, 1 if it needs a rebuild.
    subprocess.run(["make", "-q", "libs"], cwd=si, env=env, check=True)
    # The archives were built without a board map. Adding one and changing
    # the application must leave them current.
    other = si / "apps/other"
    other.mkdir(parents=True)
    (other / "app.c").write_text("#error not built by the SDK\n")
    (si / "flash.ld").touch()
    subprocess.run(["make", "-q", "libs", "APP_CASE=other"], cwd=si, env=env, check=True)
    (si / "flash.ld").unlink()
    for change in ("F5_TOOLS=..", "PI32_CLANG=/bin/false"):
        for obj in ("out/sdk/btstack/host.o", "out/sdk/btctrler/radio.o"):
            result = subprocess.run(["make", "-q", obj, change], cwd=si, env=env)
            assert result.returncode == 1, (change, obj, result.returncode)


def check_public_headers(si, env):
    # The SDK sees its implementation. An application built in the same
    # checkout sees only the include path shipped in the binary kit.
    private = si / "sdk/base/private.h"
    private.write_text("#define SDK_VALUE 1\n")
    public = si / "sdk/include_lib/base/value.h"
    public.parent.mkdir(parents=True, exist_ok=True)
    public.write_text("#define PUBLIC_VALUE 2\n")
    (si / "sdk/base/list.c").write_text(
        '#include "base/private.h"\n#include "base/value.h"\nint list = SDK_VALUE + PUBLIC_VALUE;\n')
    app = si / "apps/other/app.c"
    app.write_text('#include "base/value.h"\nint app = PUBLIC_VALUE;\n')
    command = ["make", "-s", "APP_CASE=other", "out/apps/other/app.o"]
    objects = [si / "out/apps/other/app.o", si / "out/sdk/base/list.o"]
    both = [*command, "out/sdk/base/list.o"]
    subprocess.run(both, cwd=si, env=env, check=True)
    previous = [obj.read_bytes() for obj in objects]
    public.write_text("#define PUBLIC_VALUE 3\n")
    os.utime(public, (1, 1))
    subprocess.run(["make", "-s", "libs"], cwd=si, env=env, check=True)
    subprocess.run(both, cwd=si, env=env, check=True)
    for obj, old in zip(objects, previous):
        assert obj.read_bytes() != old, f"{obj} still uses the old public header"
    subprocess.run([*both, "-q"], cwd=si, env=env, check=True)
    for path in ("base/private.h", "sdk/base/private.h"):
        app.write_text(f'#include "{path}"\n')
        result = subprocess.run(command, cwd=si, env=env, capture_output=True)
        assert result.returncode and path.encode() in result.stderr, result.stderr


def check_sdk_move(si, env):
    # A partial build updates the tool paths before it needs this object again.
    obj = "out/sdk/base/list.o"
    startup = "out/liba/br23/reset.o"
    (si / "sdk/kernel").mkdir()
    (si / "sdk/kernel/reset.S").write_text(".text\n")
    subprocess.run(["make", "-s", obj, startup], cwd=si, env=env, check=True)
    original = (si / obj).read_bytes()
    moved = (si / "sdk").rename(si.parent / "kit")
    (moved / "linker").mkdir()
    (moved / "linker/image.ld").touch()
    command = ["make", "-s", f"SDK_ROOT={moved}"]
    subprocess.run([*command, "libs"], cwd=si, env=env, check=True)
    result = subprocess.run([*command, "-q", obj], cwd=si, env=env)
    assert result.returncode == 1, (obj, result.returncode)
    subprocess.run([*command, obj, startup], cwd=si, env=env, check=True)
    assert (si / obj).read_bytes() == original, "SDK path leaked into a library member"
    libs = moved / "liba/br23"
    libs.mkdir(parents=True)
    result = subprocess.run([*command, "libs"], cwd=si, env=env, capture_output=True)
    assert result.returncode and b"Mixed SI sources" in result.stderr, result.stderr
    libs.rmdir()
    # With an output directory inside the SDK, writing the toolchain stamp
    # must not itself invalidate the next build.
    nested = [*command, f"OUT={moved}/out", "libs"]
    subprocess.run(nested, cwd=si, env=env, check=True)
    subprocess.run([*nested, "-q"], cwd=si, env=env, check=True)
    os.utime(moved / "btstack/host.c", (1, 1))
    result = subprocess.run([*nested, "-q"], cwd=si, env=env)
    assert result.returncode == 1, "missed change to external SDK source"
    moved.rename(si / "sdk")


def check_prebuilt(si, env):
    # Explicitly consuming the output directory must never regenerate its manifest.
    own = ["make", "-q", "libs", "BT_LIB_DIR=out/liba/br23"]
    subprocess.run(own, cwd=si, env=env, check=True)
    for header in (si / "sdk/include_lib/base/value.h", si / "sdk/patches/headers.sha256",
                   Path(env["SOUNDBOX"]) / "include_lib/system/generic/typedef.h"):
        saved = header.read_bytes()
        header.write_bytes(saved + b"#define NEW_FIELD 1\n")
        os.utime(header, (1, 1))
        result = subprocess.run(own, cwd=si, env=env, capture_output=True)
        assert result.returncode == 2 and b"include_lib" in result.stderr, result.stderr
        header.write_bytes(saved)

    libs = (si / "out/liba/br23").rename(si.parent / "prebuilt")
    for name in ("btstack", "btctrler"):
        (si / "sdk" / name).rename(si.parent / name)
    command = ["make", "-s", "libs", f"BT_LIB_DIR={libs}"]

    def snapshot():
        return {p: (p.stat().st_mtime_ns, p.read_bytes()) for p in libs.glob("*.a")}

    before = snapshot()
    result = subprocess.run(["make", "-s", "libs"], cwd=si, env=env, capture_output=True)
    assert result.returncode and b"No SI sources" in result.stderr, result.stderr
    subprocess.run(command, cwd=si, env=env, check=True)
    assert snapshot() == before, "make changed a prebuilt archive"
    for archive in before:
        saved = archive.rename(si.parent / archive.name)
        result = subprocess.run(command, cwd=si, env=env, capture_output=True)
        assert result.returncode and not archive.exists(), archive
        saved.rename(archive)
        assert snapshot() == before, "incomplete input pair changed"

    # Replace one member of the pair with another valid archive.
    stack, radio = libs / "btstack.a", libs / "btctrler.a"
    stack.write_bytes(radio.read_bytes())
    result = subprocess.run(command, cwd=si, env=env, capture_output=True)
    assert result.returncode and b"Mismatched Bluetooth" in result.stderr, result.stderr
    stack.write_bytes(before[stack][1])
    manifest = libs / "bluetooth.sha256"
    saved = manifest.rename(si.parent / manifest.name)
    result = subprocess.run(command, cwd=si, env=env, capture_output=True)
    assert result.returncode and not manifest.exists(), result.stderr
    saved.rename(manifest)

    # Unpacking another pair can restore timestamps older than the ELF.
    link_inputs = [*command, "out/.sources"]
    subprocess.run(link_inputs, cwd=si, env=env, check=True)
    subprocess.run([*link_inputs, "-q"], cwd=si, env=env, check=True)
    os.utime(libs / "btstack.a", (1, 1))
    result = subprocess.run([*link_inputs, "-q"], cwd=si, env=env)
    assert result.returncode == 1, "same-path archive replacement left the old link current"


def check_vendor_headers(root, env):
    # Build real objects from the application and the SDK against the same kit.
    kit, out = root / "stock", root / "out"
    asm = kit / "include_lib/driver/cpu/br23/asm"
    hci = kit / "include_lib/btctrler/hci_transport.h"
    staged = out / "soundbox/include_lib/driver/cpu/br23/asm"
    targets = {
        out / "apps/dongle/app_main.o": kit / "include_lib/system/task.h",
        out / "apps/dongle/btstack.o": kit / "include_lib/system/os/os_api.h",
        out / "apps/dongle/board/br23/io.o": asm / "gpio.h",
        out / "apps/dongle/board/br23/spi.o": asm / "spi.h",
        out / "apps/dongle/board/br23/charge.o": asm / "charge.h",
        out / "sdk/kernel/tick.o": asm / "clock.h",
        out / "sdk/storage/update_flash.o": asm / "wdt.h",
        out / "sdk/kernel/timer_list.o": kit / "include_lib/system/timer.h",
        out / "sdk/storage/update_task.o": kit / "include_lib/system/fs/sdfile.h",
        out / "sdk/storage/vm.o": asm / "crc16.h",
        out / "sdk/cpu/br23/power.o": asm / "power_interface.h",
        out / "sdk/cpu/br23/wake_source.o": asm / "power/p33.h",
        out / "sdk/system/event_registry.o": kit / "include_lib/system/init.h",
        out / "sdk/system/event.o": kit / "include_lib/system/generic/circular_buf.h",
        out / "sdk/usb/transfer.o": staged / "usb.h",
        out / "sdk/usb/mode.o": out / "soundbox/include_lib/driver/device/usb/usb_phy.h",
        out / "apps/dongle/power/battery.o": staged / "adc_api.h",
        out / "apps/dongle/user_cfg.o": kit / "include_lib/system/syscfg_id.h",
        out / "sdk/btctrler/transport.o": hci,
    }
    copy_headers(kit)
    # Earphone exposes the static timer registry but omits the SI user timer API.
    timer = kit / "include_lib/system/timer.h"
    lines = timer.read_text().splitlines(keepends=True)
    declarations = ("u16 usr_timer_add(", "void usr_timer_del(")
    timer.write_text("".join(line for line in lines if not line.startswith(declarations)))
    types = kit / "include_lib/system/generic/typedef.h"
    # AC63 exposes private FreeRTOS types and changes the VFS layout.
    # Earphone also lacks two VM calls.
    backends = {
        out / "sdk/kernel/kernel.o": "system/task.h",
        out / "sdk/kernel/mailbox.o": "system/os/os_api.h",
        out / "sdk/kernel/timer.o": "system/timer.h",
        out / "sdk/storage/vm_write.o": "system/syscfg_id.h",
        out / "sdk/storage/sd_path.o": "system/fs/fs.h",
        out / "sdk/storage/sd_mount.o": "system/generic/version.h",
    }
    command = ["make", "-s", f"PLATFORM={PLATFORM}", f"SDK_ROOT={kit}", "SDK_HEADERS_ONLY=1",
               f"OUT={out}", *targets, *backends]
    subprocess.run(command, cwd=ROOT / "si", env=env, check=True)
    for obj, header in targets.items():
        deps = obj.with_suffix(".d").read_text().split()
        required = {str(header), str(types), str(asm / "cpu.h"),
                    str(kit / "include_lib/system/malloc.h")}
        assert required.issubset(deps), (obj, required.difference(deps))
        assert os.fsencode(kit) not in obj.read_bytes(), f"Vendor path in {obj}"
    for obj, header in backends.items():
        deps = obj.with_suffix(".d").read_text().split()
        assert str(SOUNDBOX / "include_lib" / header) in deps
        assert str(kit / "include_lib" / header) not in deps
    # Earphone omits bluetooth.h. When it is present, only the command table
    # should see the vendor HCI event macros.
    header = Path("include_lib/btstack/bluetooth.h")
    vendor, local = kit / header, PLATFORM / header
    source = vendor.read_text()
    vendor.unlink()
    table = out / "apps/dongle/hci_cmds.o"
    sender = out / "sdk/btstack/hci.o"
    receiver = out / "apps/dongle/btstack.o"
    compile_host = [*command, table, sender, receiver]
    subprocess.run(compile_host, cwd=ROOT / "si", env=env, check=True)
    assert str(local) in table.with_suffix(".d").read_text()
    vendor.write_text(source)
    subprocess.run(compile_host, cwd=ROOT / "si", env=env, check=True)
    assert str(vendor) in table.with_suffix(".d").read_text()
    for obj in (sender, receiver):
        assert str(local) in obj.with_suffix(".d").read_text()
    # A wider opcode fits into the padding before the format pointer.
    vendor.write_text(source.replace("uint16_t    opcode", "uint32_t    opcode"))
    os.utime(vendor, (1, 1))
    result = subprocess.run(compile_host, cwd=ROOT / "si", env=env, capture_output=True)
    assert result.returncode and b"HCI command" in result.stderr, result.stderr
    vendor.unlink()
    # A changed ID would silently use another record on existing boards.
    ids = kit / "include_lib/system/syscfg_id.h"
    original = ids.read_text()
    ids.write_text(original + "\n#undef CFG_BT_MAC_ADDR\n#define CFG_BT_MAC_ADDR 103\n")
    os.utime(ids, (1, 1))
    result = subprocess.run(command, cwd=ROOT / "si", env=env, capture_output=True, text=True)
    assert result.returncode and "SI configuration IDs" in result.stderr, result.stderr
    ids.write_text(original)
    hci.write_text("typedef struct { int register_packet_handler, send_packet; } hci_transport_t;\n")
    os.utime(hci, (1, 1))  # Extracting the next version may preserve an older timestamp.
    result = subprocess.run(command, cwd=ROOT / "si", env=env, capture_output=True, text=True)
    assert result.returncode and "HCI transport callbacks" in result.stderr, result.stderr
    result = subprocess.run([*command, "SDK_HEADERS_ONLY=yes"], cwd=ROOT / "si", env=env,
                            capture_output=True, text=True)
    assert result.returncode and "Set SDK_HEADERS_ONLY" in result.stderr, result.stderr


def check_vendor_inputs(root, env):
    # Inspect the exact link prerequisites without copying vendor archives.
    def check_pair(build, *paths, error=None):
        result = subprocess.run([*build, "-f", "Makefile", "-f", "-", "pair"], cwd=ROOT / "si",
                                env=env, text=True, capture_output=True,
                                input="pair: $(VENDOR_LIBS)\n\t@echo $(abspath $+)\n")
        if error:
            assert result.returncode and error in result.stderr, result.stderr
        else:
            assert result.returncode == 0, result.stderr
            assert tuple(map(Path, result.stdout.split())) == paths, result.stdout

    # AC63 2.x ships its archives in cpu/br23. Switching ROM maps must
    # relink even when the selected map is older than the previous image.
    kit, out = root / "stock", root / "out"
    libs = kit / "cpu/br23/liba"
    libs.mkdir(parents=True)
    controller, size, speed = "btctrler.a", "crypto_toolbox_Osize.a", "crypto_toolbox_Ospeed.a"
    for name in (controller, size):
        (libs / name).touch()

    # The factory build may still have its own AC63 pair in the old directory.
    tools = root / "installed"
    old, installed = tools / "br23", tools / "br23-soundbox"
    for directory, toolbox in ((old, size), (installed, speed)):
        directory.mkdir(parents=True)
        for name in (controller, toolbox):
            (directory / name).touch()
    local = ["make", "-s", f"PLATFORM={PLATFORM}", f"OUT={out}", f"F5_TOOLS={tools}",
             f"F5_BR23_DIR={installed.name}", f"F5_BR23_TOOLBOX={speed}"]
    make = [*local, f"SDK_ROOT={kit}"]
    # Both builds use the installed archives. An upgrade in place can
    # preserve timestamps older than the objects built from that pair.
    relative = os.path.relpath(tools, ROOT / "si")
    headers = [*make, "SDK_HEADERS_ONLY=1"]
    for build in (local, headers):
        check_pair(build, installed / controller, installed / speed)
        check_pair([*build, f"F5_BR23_TOOLBOX={size}"], error=f"Missing {installed / size}")
        check_pair([*build, f"F5_BR23_DIR={old.name}", f"F5_BR23_TOOLBOX={size}"],
                   old / controller, old / size)
        stamp = [*build, out / ".toolchain"]
        for name in (controller, speed):
            subprocess.run(stamp, cwd=ROOT / "si", env=env, check=True)
            subprocess.run([*stamp, "-q", f"F5_TOOLS={relative}"], cwd=ROOT / "si", env=env, check=True)
            os.utime(installed / name, (1, 1))
            result = subprocess.run([*stamp, "-q"], cwd=ROOT / "si", env=env)
            assert result.returncode == 1, f"missed replacement of installed {name}"
            (installed / name).unlink()
            check_pair(build, error=f"Missing {installed / name}")
            (installed / name).touch()

    command = [*make, str(out / ".sources")]
    script = root / "board.ld"
    board = f"ROM_SCRIPT={script}"
    objects = {out / "sdk/kernel/tick.o": "clock.h", out / "apps/dongle/board/br23/spi.o": "spi.h"}
    script.write_text("rom_entry = 1;\n")
    os.utime(script, (1, 1))
    # The BR23 controller can retain the source suffix in its object names.
    member = out / "soundbox/authentication.o"
    for filename in ("authentication.o", "authentication.c.o"):
        payload = root / filename
        payload.write_text(filename)
        (libs / controller).unlink()
        ar = Path(env["PI32_CLANG"]).with_name("ar")
        subprocess.run([ar, "rcs", libs / controller, payload], env=env, check=True)
        os.utime(libs / controller, (1, 1))
        subprocess.run([*make, board, member], cwd=ROOT / "si", env=env, check=True)
        assert member.read_text() == filename

    usb = out / "soundbox/apps/common/usb/usb_config.o"
    subprocess.run([*command, board, *objects, usb], cwd=ROOT / "si", env=env, check=True)
    subprocess.run([*command, board, *objects, usb, "-q"], cwd=ROOT / "si", env=env, check=True)
    result = subprocess.run([*make, board, usb, "-q", "-W", PLATFORM / "usb/config.h"], cwd=ROOT / "si", env=env)
    assert result.returncode == 1, "changed private USB header left the Soundbox object current"
    # Replacing only the map at the same path needs a new link, but the
    # application and SDK objects still use the same declarations.
    script.write_text("rom_entry = 2;\n")
    os.utime(script, (1, 1))
    result = subprocess.run([*command, board, "-q"], cwd=ROOT / "si", env=env)
    assert result.returncode == 1, "same-path ROM replacement left the old link current"
    subprocess.run([*make, board, *objects, "-q"], cwd=ROOT / "si", env=env, check=True)
    subprocess.run([*command, board], cwd=ROOT / "si", env=env, check=True)
    alternate = libs.parent / "maskrom_stubs.ld"
    alternate.touch()
    os.utime(alternate, (1, 1))
    result = subprocess.run([*command, "-q"], cwd=ROOT / "si", env=env)
    assert result.returncode == 1, "selecting another ROM map left the old link current"

    # An older release used include_lib. Even one leftover archive makes
    # the version of the external pair ambiguous.
    legacy = kit / "include_lib/liba/br23"
    legacy.mkdir(parents=True)

    check_pair(make, libs / controller, libs / size)
    for name in (controller, size, speed):
        (legacy / name).touch()
        check_pair(make, error="Mixed BR23 archives")
        (legacy / name).unlink()
    for name in (controller, size):
        (legacy / name).touch()
    check_pair(make, error="Mixed BR23 archives")
    check_pair(headers, installed / controller, installed / speed)
    for name in (controller, size):
        (libs / name).unlink()
    check_pair(make, legacy / controller, legacy / size)

    # Soundbox and AC63 0.4 use the same directory but different toolboxes.
    (legacy / speed).touch()
    check_pair(make, error="Mixed BR23 archives")
    (legacy / size).unlink()
    check_pair(make, legacy / controller, legacy / speed)
    (legacy / speed).rename(libs / speed)
    check_pair(make, error="Mixed BR23 archives")
    (libs / speed).unlink()
    check_pair(make, error="Missing BR23 archives")
    (legacy / controller).unlink()
    check_pair(make, error="Missing BR23 archives")
    (legacy / size).touch()
    check_pair(make, error="Missing BR23 archives")
    (legacy / speed).touch()
    check_pair(make, error="BR23 archives")

    # Return to SI in two steps. Updating the toolchain for the tick leaves
    # the SPI dependency file naming headers in a directory that is gone.
    kit.rename(root / "removed")
    asm = Path(env["SOUNDBOX"]) / "include_lib/driver/cpu/br23/asm"
    for obj, header in objects.items():
        subprocess.run([*local, obj], cwd=ROOT / "si", env=env, check=True)
        deps = obj.with_suffix(".d").read_text()
        assert str(asm / header) in deps.split() and str(kit) not in deps, deps

    # An unpacked Soundbox must not pick up the AC63 size build.
    kit = root / "external-soundbox"
    shutil.copytree(SOUNDBOX, kit, copy_function=os.symlink)
    libs = kit / "include_lib/liba/br23"
    (libs / speed).rename(libs / size)
    # An explicit SDK_ROOT must supply both the checked sources and the linked archives.
    for extra in ([], [f"SOUNDBOX={SOUNDBOX}"]):
        result = subprocess.run([*local, f"SDK_ROOT={kit}", *extra, out / "soundbox/.patched"],
                                cwd=ROOT / "si", env=env, text=True, capture_output=True)
        assert result.returncode and f"{speed}: FAILED" in result.stdout, result


def prepare_driver(root):
    # A different release can still accept the patch. Recheck the original
    # before every application, even if extraction restores the timestamps.
    si = root / "si"
    kit = root / "soundbox"
    source = kit / "cpu/driver.c"
    source.parent.mkdir(parents=True)
    original = "int version = 1;\nint pin = 8;\n"
    source.write_text(original)
    patches = si / "sdk/patches"
    patches.mkdir(parents=True)
    header = kit / "include_lib/driver.h"
    header.write_text("#define PIN 8\n")
    digest = hashlib.sha256(source.read_bytes()).hexdigest()
    api = hashlib.sha256(header.read_bytes()).hexdigest()
    (patches / "SHA256SUMS").write_text(f"{digest}  cpu/driver.c\n{api}  include_lib/driver.h\n")
    (patches / "headers.sha256").write_text(f"{api}  ./driver.h\n")
    (patches / "series").write_text("pin.patch\n")
    (patches / "pin.patch").write_text(
        "--- a/cpu/driver.c\n+++ b/cpu/driver.c\n@@ -2 +2 @@\n-int pin = 8;\n+int pin = 10;\n")
    return source, original


def check_driver_sources(si, env, source, original):
    command = ["make", "-s", "out/soundbox/.patched"]
    subprocess.run(command, cwd=si, env=env, check=True)
    subprocess.run([*command, "-q"], cwd=si, env=env, check=True)
    staged = si / "out/soundbox/cpu/driver.c"
    header = si / "out/soundbox/include_lib/driver.h"
    header_mtime = header.stat().st_mtime_ns
    assert source.read_text() == original and staged.read_text() == original.replace("8", "10")
    staged.write_text("int pin = 42;\n")
    os.utime(staged, (1, 1))
    for missing in (False, True):
        if missing:
            staged.unlink()
        result = subprocess.run([*command, "-q"], cwd=si, env=env)
        assert result.returncode == 1, "stale staged source left the build current"
        subprocess.run(command, cwd=si, env=env, check=True)
        assert staged.read_text() == original.replace("8", "10")
        assert header.stat().st_mtime_ns == header_mtime, "repair of a C file touched an unchanged header"

    # A header repaired during a parallel build must reach its users on the first run.
    (si / "apps/other/pin.c").write_text('#include "driver.h"\nint pin = PIN;\n')
    obj = si / "out/apps/other/pin.o"
    build = ["make", "-s", "-j2", "APP_CASE=other", obj.relative_to(si)]
    subprocess.run(build, cwd=si, env=env, check=True)
    for missing in (False, True):
        if missing:
            (si / "out/soundbox/.patched").unlink()
        previous = obj.stat().st_mtime_ns
        header.write_text("#define PIN 42\n")
        os.utime(header, (1, 1))
        result = subprocess.run([*command, "-q"], cwd=si, env=env)
        assert result.returncode == 1, "corrupt staged header left the build current"
        subprocess.run(build, cwd=si, env=env, check=True)
        assert header.read_text() == "#define PIN 8\n"
        assert obj.stat().st_mtime_ns > previous, "stale object after header repair"
        subprocess.run([*build, "-q"], cwd=si, env=env, check=True)

    manifest = si / "sdk/patches/headers.sha256"
    saved = manifest.read_text()
    manifest.write_text("0" * 64 + "  ./driver.h\n")
    os.utime(manifest, (1, 1))
    result = subprocess.run(command, cwd=si, env=env, capture_output=True)
    assert result.returncode and b"Unexpected patched headers" in result.stderr, result
    manifest.write_text(saved)
    source.write_text(original.replace("1", "2"))
    os.utime(source, (1, 1))
    result = subprocess.run(command, cwd=si, env=env, capture_output=True)
    assert result.returncode and b"cpu/driver.c: FAILED" in result.stdout, result


def check_task_archive(root, env):
    # Both probes must read the requested SDK even after an in-place
    # upgrade with old file dates. Only build their extraction rule.
    ar = Path(env["PI32_CLANG"]).with_name("ar")
    kit, out = root / "Task SDK", root / "tasks-out"
    sdk = os.path.relpath(kit, ROOT / "si")
    target = out / "tests/sdk-tasks/tasks.o"

    def extract(goal):
        return subprocess.run(["make", "-s", f"PLATFORM={PLATFORM}", f"OUT={out}",
                               f"SDK_ROOT={sdk}", f"MAKECMDGOALS={goal}", str(target)],
                              cwd=ROOT / "si", env=env, capture_output=True, text=True)

    legacy = kit / "include_lib/liba/br23/system.a"
    current = kit / "cpu/br23/liba/system.a"
    for archive, member, goal in ((legacy, "tasks.o", "check-sdk-tasks"),
                                  (current, "tasks.c.o", "diff-sdk-tasks")):
        archive.parent.mkdir(parents=True)
        obj = root / member
        obj.write_text(member)
        subprocess.run([ar, "rcs", archive, obj], env=env, check=True)
        os.utime(archive, (1, 1))
        if archive == current:
            result = extract(goal)
            assert result.returncode and "Mixed BR23 archives" in result.stderr, result.stderr
            legacy.unlink()
        result = extract(goal)
        assert result.returncode == 0, result.stderr
        assert target.read_bytes() == obj.read_bytes()


def check_board(env):
    with tempfile.TemporaryDirectory() as root:
        sdk = Path(root) / "BR23 SDK"
        headers = Path("include_lib/driver/cpu/br23/asm")
        copy_headers(sdk)
        hci = sdk / "include_lib/btctrler/hci_transport.h"
        clock = sdk / headers / "clock.h"
        original = clock.read_text()
        relative = os.path.relpath(sdk, ROOT / "si")
        command = ["make", "-s", "check-sdk-board", f"PLATFORM={PLATFORM}",
                   f"SDK_ROOT={relative}", f"OUT={root}/out"]

        def compare(error=None):
            result = subprocess.run(command, cwd=ROOT / "si", env=env, text=True,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if error:
                assert result.returncode and error in result.stdout, (error, result.stdout)
            else:
                assert result.returncode == 0, result.stdout

        compare()
        # A leftover header at the SDK root must not mask an updated declaration.
        stale = sdk / "btctrler/hci_transport.h"
        stale.parent.mkdir()
        shutil.copyfile(hci, stale)
        # Packet types are passed as int, even though the H4 prefix takes one byte.
        source = hci.read_text()
        hci.write_text(source.replace("(*handler)(int packet_type", "(*handler)(u8 packet_type"))
        compare("hci_transport_t.register_packet_handler")
        hci.write_text(source)
        efuse = sdk / headers / "efuse.h"
        source = efuse.read_text()
        efuse.write_text(source.replace("u16 get_vbat_trim(", "u32 get_vbat_trim("))
        compare("get_vbat_trim")
        efuse.write_text(source)
        p33 = sdk / headers / "power/p33.h"
        source = p33.read_text()
        p33.write_text(source.replace("P33_CON_SET(u16", "P33_CON_SET(u8"))
        compare("P33_CON_SET")
        p33.write_text(source)
        irq = sdk / headers / "hwi.h"
        source = irq.read_text()
        irq.write_text(source.replace("void request_irq(u8 index", "void request_irq(u16 index"))
        compare("request_irq")
        irq.write_text(source)
        power = sdk / headers / "power_interface.h"
        source = power.read_text()
        power.write_text(source.replace("power_set_wvdd(u8", "power_set_wvdd(u32"))
        compare("power_set_wvdd")
        power.write_text(source)
        # A different current code changes the programmed threshold without changing the layout.
        charge = sdk / headers / "charge.h"
        source = charge.read_text()
        charge.write_text(source + "\n#undef CHARGE_FULL_mA_15\n#define CHARGE_FULL_mA_15 5\n")
        compare("Charger settings")
        charge.write_text(source)
        device = sdk / "include_lib/system/device/device.h"
        source = device.read_text()
        device.write_text(source.replace("sec(.device)", "sec(.wrong_section)"))
        compare("charge.sdk.o differ")
        device.write_text(source)
        clock.write_text(original.replace("int clk_get(", "unsigned clk_get("))
        compare("clk_get")
        clock.write_text("struct clock_critical_handler { void (*exit)(void); void (*enter)(void); };\n")
        compare("clock_critical_handler.enter")
        clock.write_text(original.replace(".clock_critical_txt", ".wrong_section"))
        compare("clock.sdk.o differ")


def check_app(env):
    with tempfile.TemporaryDirectory() as root:
        sdk = Path(root) / "Application SDK"
        copy_headers(sdk)
        shutil.copytree(PLATFORM / "include_lib", sdk / "include_lib", dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns("liba", "*.a"))
        command = ["make", "-s", "check-sdk-app", f"PLATFORM={PLATFORM}",
                   f"SDK_ROOT={sdk}", f"OUT={root}/out"]
        subprocess.run(command, cwd=ROOT / "si", env=env, check=True)

        # Catch an incompatible OS declaration even if the entry point never calls it.
        api = sdk / "include_lib/system/os/os_api.h"
        original = api.read_text()
        for name in ("os_time_dly", "os_taskq_post_type", "os_taskq_del_type",
                     "os_sem_post", "os_mutex_pend"):
            api.write_text(original.replace(name + "(", name + "(int extra, "))
            result = subprocess.run(command, cwd=ROOT / "si", env=env, capture_output=True)
            assert result.returncode and name.encode() in result.stderr, result.stderr
        api.write_text(original)

        # AC63 2.1 added a zero-initialized core in the padding after prio.
        task = sdk / "include_lib/system/task.h"
        original = task.read_text()
        assert "u8 prio;" in original
        task.write_text(original.replace("u8 prio;", "u8 prio;\n    u8 core;"))
        subprocess.run(command, cwd=ROOT / "si", env=env, check=True)

        # Widening prio can leave the same table bytes but changes its type.
        task.write_text(original.replace("u8 prio;", "u16 prio;"))
        os.utime(task, (1, 1))
        result = subprocess.run(command, cwd=ROOT / "si", env=env, capture_output=True)
        assert result.returncode and b"task_info.prio" in result.stderr, result.stderr

        # A redirected entry point passes the layout checks but changes app_main.o.
        task.write_text(original)
        core = sdk / "include_lib/system/app_core.h"
        original = core.read_text()
        core.write_text("#define start_app start_app_v2\n" + original)
        result = subprocess.run(command, cwd=ROOT / "si", env=env, capture_output=True)
        assert result.returncode and b"app_main.sdk.o differ" in result.stdout, result.stdout

        # A registration in another section would never reach the application registry.
        core.write_text(original.replace('section(".app")', 'section(".other")'))
        result = subprocess.run(command, cwd=ROOT / "si", env=env, capture_output=True)
        assert result.returncode and b"idle.sdk.o differ" in result.stdout, result.stdout


def main():
    # Leave OUT, MAKEFLAGS and the installed vendor libraries out of these builds.
    clang = Path(os.environ["PI32_CLANG"]).absolute()
    env = {"PATH": os.environ["PATH"], "PI32_CLANG": str(clang), "LC_ALL": "C"}
    with tempfile.TemporaryDirectory() as root:
        installed = Path(root) / "soundbox"
        copy_headers(installed)
        env["SOUNDBOX"] = str(installed)
        for name in ("si/Makefile", "si/sdk.mk", "tools/toolchain.env", "si/sdk/soundbox.mk",
                     "si/sdk/include_lib/base/jieli.h"):
            path = Path(root) / name
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, path)
        si = Path(root) / "si"
        sdk = si / "sdk"
        for name in ("sdk/base/list.c", "sdk/btstack/host.c", "sdk/btstack/hci.c", "sdk/btctrler/radio.c"):
            path = si / name
            path.parent.mkdir(exist_ok=True)
            path.write_text(f"int {path.stem};\n")
        check_local_settings(si.parent, env)
        source, original = prepare_driver(si.parent)
        check_archives(si, env)
        check_tool_changes(si, env)
        check_public_headers(si, env)
        check_sdk_move(si, env)
        (sdk / "btstack/hci.c").rename(sdk / "btctrler/hci.c")
        check_archives(si, env)
        check_prebuilt(si, env)
        check_driver_sources(si, env, source, original)
        env["SOUNDBOX"] = str(SOUNDBOX)
        check_vendor_headers(si.parent, env)
        check_vendor_inputs(si.parent, env)
        check_task_archive(si.parent, env)
        check_board(env)
        check_app(env)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    main()
