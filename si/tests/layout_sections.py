"""Check section ownership and both edges of fixed RAM reservations."""

import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

from tools.lto_link import native_link


CASES = {
    "COMMON": "int unclaimed;",
    ".bss.unclaimed": "static int unclaimed __attribute__((used));",
    ".text.unclaimed": "void unclaimed(void) {}",
    ".rodata.unclaimed": "const int unclaimed = 1;",
}


def check(lto_object, command):
    # Only repeat the final native link, using the build's own LTO object.
    link = native_link(command, Path(lto_object))
    clang = link[0].with_name("clang")
    with TemporaryDirectory() as tmp:
        link += ["-o", Path(tmp) / "layout.elf"]
        subprocess.run(link, check=True)
        obj = Path(tmp) / "probe.o"

        def probe(name, source, error):
            subprocess.run([clang, "-target", "pi32v2", "-mcpu=r3", "-fcommon",
                            "-ffunction-sections", "-fdata-sections",
                            "-x", "c", "-c", "-", "-o", obj],
                           input=source, text=True, check=True)
            result = subprocess.run([*link, obj], text=True, stderr=subprocess.PIPE)
            if error is None:
                result.check_returncode()
            elif not result.returncode or error not in result.stderr:
                raise SystemExit(f"Expected rejection of {name}. Linker output {result.stderr}")
            print(f"{'Rejected' if error else 'Accepted'} {name}")

        for section, source in CASES.items():
            probe(f"unclaimed {section}", source, "Unplaced application section")

        for section in (".custom", ".tws_sync_channel.14", ".sys_event.5.handler"):
            source = f'const int unclaimed __attribute__((section("{section}"))) = 1;'
            probe(f"unclaimed {section}", source, "Unplaced application section")

        probe("duplicate catalog field", "static const char word_field[2] __attribute__((used));",
              "BR23 report table offset")
        probe("short application", 'int partial __attribute__((section(".app")));',
              "Invalid BR23 application registry")
        probe("gap before application",
              'int record[8] __attribute__((section(".app"), aligned(64)));',
              "Invalid BR23 application registry")
        probe("short timer", 'int partial __attribute__((section(".hi_timer")));',
              "Invalid BR23 high-priority timer registry")
        probe("extra factory timer", 'int timer[4] __attribute__((section(".hi_timer")));',
              "Unexpected high-priority timers")

        # A local array extends the same input section as the last object.
        # USB level is followed by two padding bytes before the aligned wake state.
        for field, room, error in (("led_dma", 7, "LED DMA moved pending mode"),
                                   ("usb_level", 2, "Wake state moved controller workspace")):
            for size, expected in ((room, None), (room + 1, error)):
                name = f"{field}[{size}]"
                probe(name, f"static char {name} __attribute__((used));", expected)

        # Exhaust each RAM bank, then cross the hardware reservation.
        for section, room, error in (
                (".usb_hid_dma", 0x2BF00 - 0x11B8E, "BR23 buffers overlap interrupt vectors"),
                (".mmu_tlb_segment", 0x2FF80 - 0x2CC00, "BR23 MMU table overlaps update state")):
            for size, expected in ((room, None), (room + 1, error)):
                source = f'static char extra[{size}] __attribute__((section("{section}"), used));'
                probe(f"{section} + {size} bytes", source, expected)


if __name__ == "__main__":
    check(sys.argv[1], sys.argv[2:])
