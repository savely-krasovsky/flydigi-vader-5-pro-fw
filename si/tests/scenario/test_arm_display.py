"""Let Main draw on the strip: every state of the display, a pattern of its
own, the animations that play once and the colours of the dock."""

from hashlib import blake2b

from addresses import at, size
from arm_link import BLUETOOTH, MainLink, images, processor
from board import controller
from boot_contract import prepare_loader
from elf import sym
from files import entry
from machine import require
from nor import MAPPED, VM_DATA
from test_command import PACKET

# Where the test leaves what Main sends, clear of the inputs of MainLink.
DATA = PACKET + 0x400
# DisplayState.transport: the icon of Main. The last is of no transport.
XBOX, SWITCH, FLASHPLAY, OTHER = 0x31, 0x33, 0x34, 0x30
# DisplayState.link
SEARCHING, CONNECTED, UNPAIRED, LAST_LINK = range(4)
# DisplayState.mode
OFF, TRANSITION, PROFILE, IDLE, DOCK, CALIBRATION = range(6)
# DisplayState.battery: the charger above the level.
CHARGING, CHARGED = 0x10, 0x20
# The banks that the test waits for.
STARTUP_BANK, CHARGED_BANK = 1, 13
# AnimationPhase
PLAYING, FINISHING, WAITING = range(3)
# What the player remembers, by the names and sizes its parts have in the
# factory image.
STATE = (("bank", 1), ("next_bank", 1), ("bank_pending", 1), ("animation_mode", 4), ("phase", 4),
         ("animation_tick", 2), ("playback", 6), ("active_pattern", 320), ("blend_start", 30),
         ("blend_end", 30), ("rendered", 30), ("leds", 30))
# The longest animation that plays once: eight frames of 20 ticks.
ONCE_TICKS = 170
# A frame of the bus, and where its parts are.
FRAME = 32
SYNC_FIRST, SYNC_SECOND, COMMAND, LENGTH, PAYLOAD, CHECKSUM = 0, 1, 2, 3, 4, 31
# What the pad can put together of a pattern and of the colours.
PATTERN_LIMIT, COLOR_LIMIT = 400, 100
# Action of the command to pair.
CONNECT, PAIR = 1, 2
# The models with a start of their own, and the version that Main reports.
DRAGON_BALL_Z, ELYSIA = 144, 145
MAIN_VERSION = b"\x28\x72"
# The record of the settings, its last slot and its other wake.
SETTINGS_RECORD, LAST_SLOT, ALTERNATE_WAKE = 123, 8, 0xC6
# The records follow the marker of their bank.
MARKER = 4
# Where the pad asks its power chip for a reset.
RESET_CONTROL, RESET = 0xA0, 16


def pattern(first, last, interval, brightness):
    """A pattern of Main with a colour of its own in every frame."""
    header = bytes((0, 3, 0, first, last, interval, brightness, 10, 1, 0)) + b"\xff" * 10
    frames = bytes((17*frame + 5*led + channel) % 256
                   for frame in range(10) for led in range(10) for channel in range(3))
    return header + frames


class Strip:
    """Main with a paired Bluetooth output, and the strip of the SI."""

    def __init__(self, main, source):
        self.link = link = MainLink(main, source)
        link.default_global()
        require(not link.start(BLUETOOTH, True), "Unexpected pairing reset")
        self.si = link.si
        self.frames = []
        self.states = []
        self.results = []

    def call(self, name, data, *arguments):
        arm = self.link.arm
        arm.cpu.mem_write(DATA, data)
        self.results.append(arm.call(sym(name), DATA, *arguments, limit=10000000))
        return self.results[-1]

    def show(self, transport, link, mode=IDLE, *, battery=4, enabled=1, ticks=12):
        """A state of the display, and the strip for some ticks after it."""
        self.call("board_display", bytes((transport, link, enabled, battery, mode)))
        self.run(ticks)

    def run(self, ticks):
        si = self.si
        for _ in range(ticks):
            self.frames.extend(data for kind, data in si.next_frame() if kind == "led")
            parts = [si.load(controller(name), length) for name, length in STATE]
            parts.append(si.load(at("patterns"), size("patterns")))
            self.states.append(blake2b(b"".join(parts), digest_size=8).digest())

    def read(self, name):
        return self.si.read(controller(name), "B")[0]

    def damage(self, changes):
        """Add to bytes of the next frame of Main, by their place in it. A
        pad that has not taken the frame sends no answer, and Main reads a
        line that nothing drives: the model gives it ones."""
        si = self.si
        clock, count = si.clock, 0

        def noisy(value):
            nonlocal count
            value = (value + changes.get(count, 0)) & 255
            count += 1
            if count == 2 * FRAME:
                del si.clock
            if count > FRAME and not si.remaining:
                return 0xFF
            return clock(value)

        si.clock = noisy


def searches(strip):
    """The pad looks for its host, or for a new one, with each icon."""
    require(strip.si.read(at("runtime", "startup_slot"), "B") == (0,), "Slot without settings")
    banks = []
    for transport in (XBOX, SWITCH, FLASHPLAY, OTHER):
        for link in (SEARCHING, UNPAIRED, LAST_LINK):
            strip.show(transport, link)
            banks.append(strip.read("bank"))
    require(banks == [3, 2, 3, 5, 4, 5, 7, 6, 7, 14, 14, 14], f"Banks of a search: {banks}")
    # The same state again changes nothing, and neither does one that Main
    # cannot mean.
    strip.show(OTHER, LAST_LINK)
    strip.show(XBOX, 4)
    strip.show(XBOX, SEARCHING, enabled=2)
    require(strip.read("bank") == 14, "A state that the pad ignores")


def connected(strip):
    """A host is there. Only a low battery without a charger shows."""
    banks = []
    for battery in (1, 2, 4, 1 | CHARGING, 1 | CHARGED):
        strip.show(XBOX, CONNECTED, battery=battery, ticks=30)
        banks.append(strip.read("bank"))
    require(banks == [9, 0, 0, 0, 0], f"Banks of a connected pad: {banks}")
    strip.show(XBOX, CONNECTED, CALIBRATION, ticks=50)
    require(strip.read("bank") == 8, "Calibration")
    strip.show(XBOX, CONNECTED, PROFILE)
    require(strip.read("bank") == 0, "The mode of the profile follows the link")
    strip.show(XBOX, CONNECTED, OFF, ticks=15)
    require(strip.read("bank") == 17, "Dark strip")


def startup(strip):
    """The animation of a start plays once. A state that comes meanwhile
    waits for its end."""
    strip.show(XBOX, CONNECTED, TRANSITION, ticks=20)
    # The same state again does not start the animation anew.
    strip.show(XBOX, CONNECTED, TRANSITION, ticks=25)
    require((strip.read("bank"), strip.read("phase")) == (STARTUP_BANK, FINISHING), "Startup")
    strip.show(XBOX, SEARCHING, ticks=5)
    strip.show(XBOX, UNPAIRED, ticks=5)
    require((strip.read("bank"), strip.read("next_bank"), strip.read("bank_pending")) ==
            (STARTUP_BANK, 2, 1), "The last state waits")
    strip.run(ONCE_TICKS)
    require((strip.read("bank"), strip.read("phase"), strip.read("bank_pending")) ==
            (2, PLAYING, 0), "The state that waited")


def profiles(strip):
    """Main replaces the pattern of the profile, while the strip shows it and
    while it shows another."""
    strip.show(XBOX, CONNECTED, ticks=20)
    for data, ticks in ((pattern(0, 9, 1, 60), 45), (pattern(2, 5, 2, 100), 130),
                        (pattern(2, 5, 2, 100), 10), (pattern(3, 3, 0, 35), 10)):
        require(strip.call("upload_animation", data, len(data)) == 1, "Upload of a pattern")
        require(strip.si.load(at("patterns"), len(data)) == data, "Stored pattern")
        strip.run(ticks)
    require(strip.read("bank") == 0, "The profile plays")
    # A pattern as long as the pad can put together, and a longer one, which
    # it refuses at the chunk that does not fit.
    taken = []
    for length in (PATTERN_LIMIT, PATTERN_LIMIT + 1):
        data = pattern(1, 6, 2, 70).ljust(length, b"\x55")
        taken.append(strip.call("upload_animation", data, len(data)))
        strip.results.append(strip.si.load(at("patterns"), size("patterns")))
        strip.run(10)
    require(taken == [1, 0], f"Uploads at the limit of a pattern: {taken}")
    strip.show(XBOX, SEARCHING)
    data = pattern(0, 4, 3, 80)
    require(strip.call("upload_animation", data, len(data)) == 1, "Upload behind a search")
    strip.run(10)
    require(strip.read("bank") == 3, "A search keeps the strip")
    strip.show(XBOX, CONNECTED, ticks=70)


def charging(strip):
    """With the display off the strip shows the charger. The end of the charge
    plays once, and nothing waits for it."""
    banks = []
    for battery in (1, 2, 3, 4, 7):
        strip.show(XBOX, CONNECTED, battery=battery | CHARGING, enabled=0, ticks=25)
        banks.append(strip.read("bank"))
    require(banks == [10, 11, 11, 12, 12], f"Banks of a charge: {banks}")
    strip.show(XBOX, CONNECTED, battery=4, enabled=0, ticks=10)
    require(strip.read("bank") == 0, "No charger")
    strip.show(XBOX, CONNECTED, battery=4 | CHARGED, enabled=0, ticks=ONCE_TICKS)
    require((strip.read("bank"), strip.read("phase")) == (CHARGED_BANK, WAITING), "Charged")
    frames = len(strip.frames)
    strip.run(10)
    # The same state again does not play it anew.
    strip.show(XBOX, CONNECTED, battery=4 | CHARGED, enabled=0, ticks=10)
    require(len(strip.frames) == frames, "The strip rests after the animation")
    strip.show(XBOX, CONNECTED, ticks=20)
    require((strip.read("bank"), strip.read("phase")) == (0, PLAYING), "The profile returns")


def dock(strip):
    """In the dock Main sends the colours themselves."""
    strip.show(XBOX, CONNECTED, DOCK, ticks=5)
    frames = len(strip.frames)
    strip.run(5)
    require(len(strip.frames) == frames, "The player leaves the strip to Main")
    for colors in (bytes(range(30)), bytes(range(200, 230)), bytes(30)):
        require(strip.call("upload_colors", colors, len(colors)) == 1, "Upload of colours")
        strip.run(3)
        require(strip.si.load(controller("leds"), 30) == colors, "Colours of the dock")
    require(len(strip.frames) == frames + 3, "One transfer for each upload")
    # Fewer colours than the strip has are taken and not shown.
    require(strip.call("upload_colors", bytes(range(24)), 24) == 1, "Upload of a short strip")
    strip.run(3)
    require(strip.si.load(controller("leds"), 30) == bytes(30), "A short strip is ignored")
    # More than the strip has, up to what the pad can put together and past it.
    taken = []
    for length in (36, COLOR_LIMIT, COLOR_LIMIT + 1):
        taken.append(strip.call("upload_colors", bytes(range(length)), length))
        strip.run(3)
        strip.results.append(strip.si.load(controller("leds"), 30))
    require(taken == [1, 1, 0], f"Uploads at the limit of the colours: {taken}")
    strip.show(XBOX, CONNECTED, ticks=30)


def noise(strip):
    """A frame that the line has damaged changes nothing, whichever of its
    parts took the damage. The last two are damage that the checksum misses:
    another length, and a command that the pad does not know."""
    strip.show(XBOX, SEARCHING)
    for changes in ({SYNC_FIRST: 1}, {SYNC_SECOND: 1}, {SYNC_FIRST: 1, SYNC_SECOND: 1},
                    {PAYLOAD: 1}, {CHECKSUM: 1}, {LENGTH: 1, CHECKSUM: 1},
                    {COMMAND: 64, CHECKSUM: 64}):
        strip.damage(changes)
        strip.show(SWITCH, UNPAIRED, ticks=4)
        require(strip.read("bank") == 3, f"A damaged frame: {changes}")
    strip.show(SWITCH, UNPAIRED)
    require(strip.read("bank") == 4, "The frame that arrives whole")


def models(strip):
    """Main names the model of the pad, which picks the animations of a start
    and of a full charge. The pad keeps the last model that it knows."""
    banks = []
    for model in (DRAGON_BALL_Z, ELYSIA, ELYSIA + 1):
        require(strip.call("board_version", MAIN_VERSION, DATA + 16, model) == 1, "Identity")
        strip.show(XBOX, CONNECTED, TRANSITION, ticks=ONCE_TICKS)
        banks.append(strip.read("bank"))
        strip.show(XBOX, CONNECTED, battery=4 | CHARGED, enabled=0, ticks=ONCE_TICKS)
        banks.append(strip.read("bank"))
        strip.show(XBOX, CONNECTED)
    require(banks[2:] == banks[2:4] * 2 and len(set(banks)) == 4 and
            not {STARTUP_BANK, CHARGED_BANK} & set(banks),
            f"Banks of a start and of a full charge by model: {banks}")


def pairing(strip):
    """Main asks for a connection, which the pad only acknowledges, and then
    for a new host, for which the pad restarts. It finds what it has stored:
    the model, and settings that the test has put beside it."""
    arm, si, link = strip.link.arm, strip.si, strip.link
    resets = []
    for action in (CONNECT, PAIR):
        strip.results.append(arm.call(sym("board_pair"), action, limit=10000000))
        resets.append(bool(si.p33.regs.get(RESET_CONTROL, 0) & RESET))
        strip.results.append(si.requests[-1])
    require(resets == [False, True], f"Only a new host restarts the pad: {resets}")

    stored = bytearray(si.contents())
    free = VM_DATA - MAPPED + MARKER
    while (header := int.from_bytes(stored[free:free+4], "little")) != 0xFFFFFFFF:
        free += 4 + (header >> 20)
    settings = entry(SETTINGS_RECORD, bytes((0x55, 2, LAST_SLOT, 1, 0, ALTERNATE_WAKE)) + bytes(18))
    stored[free:free+len(settings)] = settings
    link.bus.si = link.si = strip.si = new = processor(link.source)
    new.requests = si.requests
    new.store(MAPPED, bytes(stored))
    prepare_loader(new)
    new.dispatch_without_peers(True, None)
    strip.results.append(new.start_host(BLUETOOTH.si_mode, 1))
    strip.show(XBOX, CONNECTED, TRANSITION, ticks=ONCE_TICKS)
    kept = (new.read(at("runtime", "startup_slot"), "B")[0], strip.read("wake_variant"),
            strip.read("bank"))
    require(kept == (LAST_SLOT, ALTERNATE_WAKE, 20), f"What the pad has stored: {kept}")


def run(main, source):
    strip = Strip(main, source)
    for step in (searches, connected, startup, profiles, charging, dock, noise, models, pairing):
        step(strip)
    si, link = strip.si, strip.link
    return dict(requests=si.requests, replies=link.bus.replies, frames=strip.frames,
                states=strip.states, results=strip.results, nor=si.contents())


def test_arm_display(main, elf, app):
    main = main.read_bytes()
    factory, image = images(elf, app)
    original = run(main, factory)
    rebuilt = run(main, image)
    for kind, expected in original.items():
        require(rebuilt[kind] == expected, f"Display {kind}")
    require(len(set(original["frames"])) > 150, "Frames of the strip")
