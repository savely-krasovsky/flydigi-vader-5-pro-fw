"""Let Main draw on the strip: every state of the display, a pattern of its
own, the animations that play once and the colours of the dock."""

from hashlib import blake2b

from addresses import at, size
from arm_link import BLUETOOTH, MainLink, images
from board import controller
from elf import sym
from machine import require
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


def searches(strip):
    """The pad looks for its host, or for a new one, with each icon."""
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
    for battery in (1, 4, 1 | CHARGING, 1 | CHARGED):
        strip.show(XBOX, CONNECTED, battery=battery, ticks=30)
        banks.append(strip.read("bank"))
    require(banks == [9, 0, 0, 0], f"Banks of a connected pad: {banks}")
    strip.show(XBOX, CONNECTED, CALIBRATION, ticks=50)
    require(strip.read("bank") == 8, "Calibration")
    strip.show(XBOX, CONNECTED, PROFILE)
    require(strip.read("bank") == 0, "The mode of the profile follows the link")
    strip.show(XBOX, CONNECTED, OFF, ticks=15)
    require(strip.read("bank") == 17, "Dark strip")


def startup(strip):
    """The animation of a start plays once. A state that comes meanwhile
    waits for its end."""
    strip.show(XBOX, CONNECTED, TRANSITION, ticks=45)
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
    strip.results.append(strip.call("upload_colors", bytes(range(36)), 36))
    strip.run(3)
    strip.results.append(strip.si.load(controller("leds"), 30))
    strip.show(XBOX, CONNECTED, ticks=30)


def run(main, source):
    strip = Strip(main, source)
    for step in (searches, connected, startup, profiles, charging, dock):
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
