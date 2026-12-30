"""Upload Flashplay profiles as the phone does and play them from Main: every
kind of binding, the sequences, the stick and motion bindings and the commands."""

from hashlib import blake2b
from struct import pack

from arm_link import images
from gamepad_profiles import (AIM, AIM_HELD, CANCEL_MOTION, CENTER, CENTER_HELD, CHORD, DELAYED,
                              DIRECT, DIRECTION, DRAG, EASE, FOLLOW, HOLD, LEFT, LOCK, ON_RELEASE,
                              PAN, PRIORITY, RELEASE, REPEAT, REPLACE, RIGHT, SEQUENCE, SWITCH, TAP,
                              TOGGLE, WHILE_HELD)
from addresses import field
from board import controller
from host_radio import TX, input_notification
from machine import require
from test_arm_flashplay import Flashplay, checked

MODIFIER, THRESHOLD, AUXILIARY, PULSE = 6, 24, 50, 51
# Versions of a profile. The older one has no chords and no auxiliary gains.
LEGACY, CURRENT = 0xBB, 0xCC
# The right trigger as a source: it presses the contact of a locked stick.
RT = 13
# The directions of the right stick and then of the left one, as sources.
DIRECTIONS = range(64, 72)
# Commands of 20 bytes.
TURN, OUTPUT, WRITE, CLEAR, APPLY, FEEDBACK, READ = 0x40, 0x41, 0x51, 0x52, 0x53, 0x55, 0x5F
# The state of the mapper, by the names and sizes its parts have in the factory image.
STATE = (("mapping", 148), ("tracks", 216), ("chords", 36), ("hold_ticks", 32),
         ("previous_active", 6), ("axis_directions", 2), ("touch_alternate", 1),
         ("flashplay_input", 16), ("feedback", 16), ("feedback_buttons", 4), ("le_idle", 2),
         ("mapping_mode", 1))
# The LLID of a whole message of the host. The link layer has others of its own.
MESSAGE = 2
# Mapper outputs.
TOUCH, ALTERNATING, DIRECT_REPORT, PAUSED = range(4)
BLOCK = 16
# Where an upload has the bindings of each kind, and how many fit there.
# The rest of each kind comes after the steps.
AXES, MOTIONS, BUTTONS, STEPS = (16, 9, 2), (34, 8, 10), (114, 4, 40), (274, 8, 60)
MORE = {AXES: (874, 1), MOTIONS: (754, 5), BUTTONS: (794, 20)}
UPLOAD_END = 883

# Bits of Main's buttons that reach the SI as they are, in the order of the
# sources that the profiles below name. The last is SELECT, which the SI also
# passes on as it is for some frames.
BITS = (4, 5, 7, 8, 10, 6)
SELECT = 1 << 5
REST = (0, 0, 0, 0)
PUSHED = (13000, -21000, 26000, -15000)
EDGE = (32767, 0, 0, -32767)
# A stick on its way back to the middle.
HALF, LOW = (5000, -8000, 10000, -6000), (2500, -4000, 5000, -3000)
# Rotation that takes a contact off the screen within a few frames.
FLING = (2400, -9000, 600, 0, 0, 0)
# Rotation that leaves a contact on the screen for some frames.
TILT = (60, -110, 20, 0, 0, 0)


def mask(sources):
    """The buttons of Main for a mask of the sources 0 to 4."""
    return sum(1 << bit for source, bit in enumerate(BITS) if sources >> source & 1)


def source(number):
    return BITS[number] if number < len(BITS) else number


def upload_image(*, axes=(), motion=(), buttons=(), steps=(), turn=0, version=CURRENT):
    """A profile in the order of an upload. What is not bound is ff."""
    data = bytearray(b"\xff" * UPLOAD_END)
    data[:16] = bytes((0xFD, version)) + bytes(13) + bytes((turn,))
    motion = [(source(row[0]), *row[1:]) for row in motion]
    buttons = [(source(row[0]), *row[1:]) for row in buttons]
    for place, rows in ((AXES, axes), (MOTIONS, motion), (BUTTONS, buttons), (STEPS, steps)):
        start, size, count = place
        later, _ = MORE.get(place, (0, 0))
        for index, row in enumerate(rows):
            require(len(row) == size, "Size of a binding")
            at = start + size*index if index < count else later + size*(index - count)
            data[at:at+size] = bytes(value & 255 for value in row)
    return bytes(data)


class Phone(Flashplay):
    """The phone of test_arm_flashplay, with Main's sticks and motion."""

    # Main sent a sample with motion in it.
    moved = False

    def __init__(self, main, source):
        super().__init__(main, source)
        # What the mapper remembers after each frame. A timer that runs a
        # frame longer shows here before it shows in a report, if it ever does.
        self.states = []

    def outgoing(self):
        """What the radio holds: messages for the host, and what the link
        layer says on its own in a long silence."""
        si = self.si
        packets = []
        for packet in si.read(TX, "II"):
            if packet:
                header, size = si.read(packet + field("LePacket.header"), "HB")
                kind = header >> 4 & 3
                packets.append(si.l2cap_payload(packet) if kind == MESSAGE else
                               bytes((kind,)) + si.load(packet + field("LePacket.payload"), size))
        return packets

    def frame(self, sources=0, sticks=REST, motion=None, triggers=(0, 0)):
        """One sample of Main. Returns the reports that the SI queued for it."""
        self.complete()
        link = self.link
        link.elapse()
        link.controls.put("controls.sticks", pack("<4h", *sticks))
        if motion is not None:
            # In this mode Main sends the corrected sample, not the raw one.
            # The acceleration follows the rotation.
            link.controls.put("controls.gyro", pack("<6h", *motion))
        link.controls.sample(mask(sources), triggers, motion)
        link.poll()
        link.controls.update()
        self.events.extend(self.si.next_frame())
        self.moved |= any(self.si.requests[-1][13:25])
        self.states.append(blake2b(b"".join(
            self.si.load(controller(name), length) for name, length in STATE), digest_size=8).digest())
        return self.outgoing()

    def send(self, command, *sample):
        """A command, which takes the place of the input of one frame."""
        self.receive(b"\x52\x27\0" + command)
        return self.frame(*sample)

    def long(self, opcode, page=0, block=0, data=bytes(BLOCK), answered=True):
        """A command of 20 bytes. Its answer waits behind the reports that the
        radio still holds, so it may come some frames later."""
        command = checked(bytes((opcode, page, block)) + data)
        if opcode == READ:
            answer = input_notification(bytes((0xBB, 0x30+page, block)) + bytes(17))[:10]
        else:
            answer = input_notification(b"\xaa\xcc" + command[-2:])
        replies = self.send(command)
        for _ in range(8):
            if not answered or any(reply.startswith(answer) for reply in replies):
                return
            replies = self.frame()
        require(False, f"Command {opcode:#x} answered")

    def load(self, output=TOUCH, **profile):
        """Replace the profile. Blocks without a binding stay as CLEAR left them."""
        image = upload_image(**profile)
        self.long(CLEAR)
        for offset in range(0, len(image), BLOCK):
            block = image[offset:offset+BLOCK]
            if block.count(0xFF) != len(block):
                self.long(WRITE, offset >> 7, offset >> 4 & 7, block.ljust(BLOCK, b"\xff"))
        self.long(TURN, profile.get("turn", 0))
        self.long(APPLY)
        self.long(OUTPUT, output)
        # Let the releases of the last profile go out.
        for _ in range(4):
            self.frame()

    def play(self, frames):
        """Frames of sources, or of (sources, sticks, motion, triggers)."""
        reports = 0
        for frame in frames:
            reports += len(self.frame(*(frame if isinstance(frame, tuple) else (frame,))))
        return reports


def buttons(phone):
    """A contact for each way a button can hold it."""
    for kind in (DIRECT, TAP, DELAYED, CANCEL_MOTION, RELEASE):
        phone.load(buttons=((0, kind, 80, 120),))
        reports = phone.play([1]*7 + [0]*6)
        require(reports, f"A contact for a button of kind {kind}")
    for first, second in ((DIRECT, REPLACE), (DELAYED, REPLACE), (TAP, REPLACE), (TAP, DELAYED),
                          (DIRECT, DELAYED), (RELEASE, REPLACE), (TAP, TAP)):
        phone.load(buttons=((0, first, 40, 40), (1, second, 80, 80)))
        phone.play((1, 3, 3, 3, 3, 3, 3, 3, 2, 0))
    # Bit seven of a key of a chord lets that key pass as well.
    for keep in range(4):
        first, second = BITS[0] | (keep & 1) << 7, BITS[1] | (keep & 2) << 6
        phone.load(buttons=((32, CHORD, first, second), (32, DIRECT, 80, 80),
                            (0, DIRECT, 40, 40), (1, DIRECT, 90, 90)))
        phone.play((1, 3, 1, 0, 2, 3, 2, 0, 3, 3, 3, 3, 2, 0, 1, 1, 1, 1, 3, 0))


def sticks(phone):
    """The sticks move a contact, alone and under a button."""
    for kind in (FOLLOW, EASE, DIRECTION):
        phone.load(axes=((kind, 100, 130, 45, 35, 2, 2, 3, 60),)*3)
        phone.play((0, PUSHED if i in (1, 2, 5, 6, 7, 8) else REST) for i in range(15))
    for kind in (AIM, TOGGLE, LEFT, RIGHT, SWITCH, PAN, THRESHOLD, LOCK, REPEAT, AIM_HELD, CENTER,
                 DRAG, PRIORITY, HOLD, CENTER_HELD):
        phone.load(motion=((0, kind, 100, 130, 45, 35, 6, 7),),
                   axes=((FOLLOW, 110, 120, 100, 110, 0, 0, 0, 0),))
        phone.play((int(i < 7 or i > 12), PUSHED if i in (1, 2, 5, 6, 14, 15) else REST, TILT,
                    (200, 90) if i in (3, 4) else (0, 0)) for i in range(18))
    for side in (LEFT, RIGHT, SWITCH):
        phone.load(motion=((0, side, 120, 120, 10, 5, 0, 0),), buttons=((1, REPLACE, 40, 60),))
        phone.play((sources, (0, -22000, 13000, 0)) for sources in (1, 3, 3, 3, 3, 3, 3, 3, 2, 0))
        # A contact follows its stick smoothly back to the middle, once it
        # is past the frames that limit its first travel.
        phone.play((1, position, TILT) for position in (PUSHED,)*8 + (HALF,)*3 + (LOW,)*4)
    # For some frames after a stick has had a contact, a delayed or a
    # repeated one does not go down.
    for kind in (DELAYED, REPEAT):
        phone.load(motion=((0, LEFT, 120, 120, 10, 5, 0, 0), (2, REPEAT, 90, 110, 1, 2, 3, 0)),
                   buttons=((1, DELAYED, 40, 60),))
        later = 2 if kind == DELAYED else 4
        phone.play([(1, PUSHED)]*4 + [(0, REST)] + [(later, REST)]*14 + [0]*3)
    # A contact that was held for more than twelve frames stays after the release.
    for count in (2, 12, 14):
        phone.load(motion=((0, HOLD, 100, 100, 40, 10, 3, 2),))
        phone.play([1]*count + [0]*3)


def modifiers(phone):
    """Buttons that change what a stick does to its contact."""
    follow = (FOLLOW, 110, 120, 100, 110, 0, 0, 0, 0)
    # Finer movement while the button is held.
    phone.load(buttons=((1, MODIFIER, 0, 0),), axes=(follow,))
    phone.play((sources, PUSHED) for sources in (0, 0, 0, 0, 2, 2, 2, 2, 0, 0, 2, 2))
    # Another gain for the contact of a button and a stick.
    phone.load(buttons=((1, AUXILIARY, 131, 0),), motion=((0, LEFT, 120, 120, 41, 37, 0, 0),))
    phone.play((sources, PUSHED) for sources in (1, 1, 1, 1, 3, 3, 3, 1, 1, 0))
    # The contact of the left stick lifts and comes down once more.
    phone.load(buttons=((1, PULSE, 0, 0),), axes=(follow,))
    phone.play([(0, PUSHED)]*4 + [(2, PUSHED)]*2 + [(0, PUSHED)]*22)
    # An eased contact follows its stick back as smoothly as a held one, but
    # not from the edge.
    for start in (PUSHED, EDGE):
        phone.load(axes=((EASE, 80, 90, 60, 70, 0, 0, 0, 0),)*3)
        phone.play((0, position) for position in (start,)*8 + (HALF,)*3 + (LOW,)*4 + (REST,)*3)
    # A delayed button waits for the contact of a stick to lift. How long
    # shows only when the stick lets go at about the same time.
    for early in range(4):
        phone.load(motion=((0, LEFT, 120, 120, 10, 5, 0, 0),), buttons=((1, DELAYED, 40, 60),))
        phone.play([(1, PUSHED)]*(4 + early) + [(3, PUSHED)]*(4 - early) + [(2, REST)]*14 + [0]*3)


def corners(phone):
    """Paths that take a particular profile or a particular moment."""
    follow = (FOLLOW, 110, 120, 100, 110, 0, 0, 0, 0)
    aim = (AIM, 100, 100, 40, 40, 0, 0, 0, 0)
    faint = (1500, -1200, 1800, 900)
    # A stick bound as motion moves the contact of the motion, alone and
    # under a binding that has priority. A faint push has its own gain.
    phone.load(axes=(aim,)*3)
    phone.play((0, position) for position in (PUSHED,)*5 + (faint,)*5 + (REST,)*3)
    phone.load(axes=(aim,)*3, motion=((0, PRIORITY, 100, 130, 45, 35, 6, 7),))
    phone.play((sources, PUSHED, TILT) for sources in (1, 1, 1, 1, 0, 0))
    # Motion that runs off the screen lifts the contact. A held one starts again.
    for kind in (AIM, AIM_HELD, PRIORITY):
        phone.load(motion=((0, kind, 100, 130, 45, 35, 6, 7),))
        phone.play((int(i < 12), REST, FLING) for i in range(15))
    # A held motion takes the contact from the ones before it, after a pause.
    for first in (AIM, PRIORITY, AIM_HELD):
        phone.load(motion=((0, first, 100, 130, 45, 35, 6, 7), (1, AIM_HELD, 60, 70, 30, 30, 5, 5)))
        phone.play((sources, REST, TILT) for sources in (1, 1, 1, 3, 3, 3, 3, 3, 2, 2, 0))
    # A locked stick: the trigger presses its contact, and a binding of the
    # trigger itself is passed over. Other contacts wait.
    locked = dict(motion=((0, LOCK, 100, 100, 20, 20, 0, 0), (RT, AIM, 60, 60, 9, 9, 1, 1)),
                  buttons=((1, DIRECT, 40, 40),))
    for output in (TOUCH, DIRECT_REPORT):
        phone.load(output=output, **locked)
        phone.play((sources, PUSHED, TILT, (0, level)) for sources, level in
                   ((1, 0),)*4 + ((1, 200),)*4 + ((3, 200),)*3 + ((0, 0),)*3)
    # A held contact that is pressed again before it fades.
    phone.load(motion=((0, HOLD, 100, 100, 40, 10, 3, 2),))
    phone.play([1]*14 + [0]*2 + [1]*3 + [0]*4 + [1]*2 + [0]*3)
    # It fades when its time is over, which the profile gives in tens of frames.
    phone.load(motion=((0, HOLD, 100, 100, 40, 10, 3, 2),))
    phone.play([1]*14 + [0]*36)
    # A pan leaves the screen by a margin and no further.
    phone.load(motion=((0, PAN, 100, 100, 127, 127, 0, 0),))
    phone.play([(1, EDGE)]*40 + [(0, REST)]*2)
    # A pan waits while another stick has a contact.
    phone.load(motion=((0, PAN, 100, 100, 30, 30, 0, 0), (1, LEFT, 60, 60, 10, 5, 0, 0)))
    phone.play((sources, position) for sources, position in
               ((1, PUSHED),)*3 + ((3, PUSHED),)*3 + ((1, PUSHED),)*3 + ((1, REST),)*2 +
               ((1, PUSHED),)*3 + ((0, REST),)*2)
    # The directions of the sticks press buttons of their own.
    phone.load(buttons=tuple((direction, DIRECT, 20 + 10*i, 30 + 10*i)
                             for i, direction in enumerate(DIRECTIONS)), axes=(follow,),
               motion=((DIRECTIONS[1], LEFT, 120, 120, 10, 5, 0, 0),
                       (DIRECTIONS[6], AIM_HELD, 60, 70, 30, 30, 5, 5)))
    for x, y in ((0, 30000), (30000, 0), (0, -30000), (-30000, 0), (22000, 22000)):
        phone.play([(0, (x, y, -x, -y))]*3 + [(0, REST)]*2)
    # A chain that its button starts again, one whose stick is at rest, and
    # one with a step of no known kind.
    steps = tuple((kind, 120, 140, 12, 8, 6, 1, 0xFF) for kind in (5, 9))
    for step in range(2):
        phone.load(buttons=((0, SEQUENCE, step, BITS[1]),), steps=steps)
        phone.play((1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0))
    # The older version of a profile ranks its motions by kind alone.
    phone.load(version=LEGACY, axes=(follow,),
               motion=((0, AIM, 100, 130, 45, 35, 6, 7), (1, PRIORITY, 60, 70, 30, 30, 5, 5),
                       (2, LEFT, 120, 120, 10, 5, 0, 0)),
               buttons=((32, CHORD, BITS[3], BITS[4]), (32, DIRECT, 80, 80), (1, MODIFIER, 0, 0)))
    phone.play((sources, PUSHED, TILT) for sources in (1, 1, 3, 3, 2, 4, 4, 24, 24, 0))
    # While the phone maps, it gets the controls as they are and no contacts.
    phone.load(buttons=((0, DIRECT, 80, 120),))
    phone.send(bytes.fromhex("ac 01"))
    phone.play((sources, PUSHED, TILT, (40, 220)) for sources in (1, 1, 3, 0))
    phone.send(bytes.fromhex("ac 00"))
    phone.play((1, 1, 0))
    # The controls go on for 255 frames after the mapping mode. After 601
    # more with nothing to send, the count of packets in flight starts anew.
    # A command that does nothing keeps the link from timing out.
    phone.load()
    for _ in range(24):
        phone.play([0] * 40)
        phone.send(b"\0")
    phone.load(buttons=((0, DIRECT, 80, 120),))
    phone.play((1, 1, 0, 0))


def raw(x, y):
    """A stick that the SI reads as x and -(y + 1) off the middle: Main sends
    the second axis turned over."""
    return 256*x + 128, 256*y + 128


def thresholds(phone):
    """Input on both sides of the limits that the mapper compares with."""
    # A stick presses its direction from an activity of 81. This push gives
    # the left stick 80 and the right one 81.
    phone.load(axes=((DIRECTION, 100, 130, 45, 35, 2, 2, 3, 60),)*3,
               buttons=tuple((direction, DIRECT, 20 + 10*i, 30 + 10*i)
                             for i, direction in enumerate(DIRECTIONS)))
    phone.play([(0, (21000, 0, 0, 21000))]*3 + [(0, REST)]*2)
    # A push as far across as along counts as one along.
    phone.play([(0, raw(90, 89) * 2)]*3 + [(0, REST)]*2)
    # Pushes with an activity of 114, 115 and 116. Above 115 a delayed
    # contact starts at once, and from 115 an eased one follows its stick back
    # at once.
    for push in (raw(89, 58), raw(90, 57), raw(90, 58)):
        phone.load(axes=((FOLLOW, 110, 120, 100, 110, 3, 4, 0, 20),)*3)
        phone.play([(0, push + (0, 0))]*3 + [(0, REST)]*4)
        phone.load(axes=((EASE, 80, 90, 60, 70, 0, 0, 0, 0),)*3)
        phone.play([(0, (0, 0, 32767, 0))]*6 + [(0, (0, 0) + push)]*3 + [(0, REST)]*3)
    # The contact of a button and a stick follows the stick back at once
    # from a travel of 115. These pushes have 114, 115 and 116.
    for back in (26500, 26700, 26900):
        phone.load(motion=((0, LEFT, 120, 120, 10, 5, 0, 0),))
        phone.play([(1, (0, -32767, 0, 0))]*8 + [(1, (0, -back, 0, 0))]*3 + [0]*3)
    # When the button lets go in the first frames of a contact, the contact
    # stays with its stick from a travel of 30. The stick comes back to a
    # travel of 27, 28, 30, 31 and 32 before the button does.
    phone.load(motion=((0, LEFT, 120, 120, 10, 5, 0, 0),))
    for byte in range(25, 30):
        push = (0, -256*byte - 128, 0, 0)
        phone.play([(1, (0, -12000, 0, 0))]*2 + [(1, push)] + [(0, push)]*3 + [(0, REST)]*3)
    # A held contact stays from twelve frames on: 13 presses count as twelve.
    phone.load(motion=((0, HOLD, 100, 100, 40, 10, 3, 2),))
    phone.play([1]*13 + [0]*3)
    # A shorter press leaves it only when the motion took it 200 units away.
    for far in (199, 200, 201):
        for x, y in ((far, 0), (-far, 0), (0, far), (0, -far)):
            phone.load(motion=((0, HOLD, 100, 100, 48, 48, 3, 2),))
            phone.play([(1, REST, (x, y, 0, 0, 0, 0))] + [(1, REST, (0,)*6)]*2 +
                       [(0, REST, (0,)*6)]*3)
    # A pan stops 4096 units past each edge of the screen. From there the way
    # back to the screen takes as long whatever was pushed on. A contact past
    # the top or the left edge, or one that stands at its limit, is not
    # reported, so a command keeps the link from timing out.
    phone.load(motion=((0, PAN, 100, 100, 127, 127, 0, 0),))
    for push, frames in (((0, -32767), 52), ((0, 32767), 88), ((32767, 0), 52), ((-32767, 0), 88)):
        for start in range(0, frames, 30):
            phone.play([(1, (0, 0) + push)] * min(30, frames - start))
            phone.send(b"\0", 1, (0, 0) + push)
    phone.play([(0, REST)]*2)
    # A drag takes five frames at the least, whatever the profile asks for.
    for frames in (2, 5):
        phone.load(motion=((0, DRAG, 100, 130, 45, 35, frames, 7),))
        phone.play([1]*10 + [0]*3)
    # SELECT sends the controls as they are for two frames more.
    phone.load(buttons=((0, DIRECT, 80, 120),))
    phone.play((SELECT, 0, 0, 0, 0, SELECT | 1, 1, 1, 0, 0))


def sequences(phone):
    """A button starts a chain of steps, of each kind of step."""
    follow = (FOLLOW, 110, 120, 100, 110, 0, 0, 0, 0)
    steps = tuple((kind, 120, 140, 12, 8, 6, 1, kind if kind < 8 else 0xFF)
                  for kind in range(1, 9))
    for kind in (SEQUENCE, ON_RELEASE, WHILE_HELD):
        phone.load(buttons=((0, kind, 0, BITS[1]),), steps=steps, axes=(follow,))
        phone.play((int(i < 5 or kind == WHILE_HELD), PUSHED) for i in range(75))
        # The second button cancels the chain.
        phone.play([1]*4 + [3]*3 + [0]*3)


def turned(phone):
    """Each way to turn the screen, with all three kinds of binding, and each output."""
    follow = (FOLLOW, 110, 120, 100, 110, 0, 0, 0, 0)
    ease = (EASE, 80, 90, 60, 70, 0, 0, 0, 0)
    profile = dict(axes=(follow, ease, follow),
                   motion=((0, RIGHT, 126, 130, 6, 3, 2, 0), (1, SWITCH, 120, 155, 4, 3, 2, 100),
                           (2, REPEAT, 90, 110, 1, 2, 3, 0)) + ((2, AIM, 60, 60, 9, 9, 1, 1),)*9,
                   buttons=((3, CANCEL_MOTION, 140, 150), (4, DELAYED, 70, 80)) +
                   ((4, DIRECT, 30, 30),)*40)
    held = (0, 1, 1, 1, 0, 2, 3, 3, 0, 4, 5, 7, 6, 4, 0, 4, 4, 12, 16, 17, 16, 16, 0)
    for turn in range(4):
        phone.load(turn=turn, **profile)
        phone.play((sources, (21000, 27000, -19000, -29000), TILT) for sources in held)
    for output in (ALTERNATING, DIRECT_REPORT, PAUSED):
        phone.load(output=output, **profile)
        phone.play((sources, PUSHED, TILT, (40, 220)) for sources in held)


def commands(phone):
    """What the phone asks besides the profile."""
    phone.load(buttons=((0, DIRECT, 80, 120),))
    for page in range(8):
        for block in (0, 3, 7):
            phone.long(READ, page, block)
    # Neither a block past the eighth nor a command with a wrong sum is answered.
    phone.long(READ, 8, 0, answered=False)
    phone.long(READ, 0, 8, answered=False)
    phone.send(bytes((WRITE, 0, 0)) + bytes(17))
    phone.long(0x77)
    for short in ("ac 01", "ac 00", "ba c0", "ba 00", "a5 01", "a5 02", "a5 a0 00 00",
                  "a5 a0 00 01", "11 80 40", "11 00 00", "00", "ac 01 00 00 00"):
        phone.send(bytes.fromhex(short))
    # A press of the first source, and holding the second, shake the grips.
    binding = bytes((1, BITS[0], 0, 204, 6, 0, BITS[1], 1, 128, 0, 1, 0xFF, 0, 0, 0, 2))
    phone.long(FEEDBACK, data=binding)
    phone.play((1, 1, 0, 0, 2, 2, 2, 2, 3, 0, 0, 0, 0, 0, 0, 0))
    phone.long(FEEDBACK, data=bytes(1) + binding[1:])
    phone.play((1, 1, 0, 2, 2, 0))


def run(main, source):
    phone = Phone(main, source)
    phone.connect()
    # The first 30 touch reports are not sent.
    phone.play(i & 1 for i in range(30))
    for part in (buttons, sticks, modifiers, corners, thresholds, sequences, turned, commands):
        part(phone)
    phone.complete()
    require(phone.moved, "Motion in a sample of Main")
    require(phone.si.contents() == phone.saved, "A profile in RAM changed NOR")
    return dict(requests=phone.si.requests, replies=phone.link.bus.replies, events=phone.events,
                radio=phone.transfers, nor=phone.saved, states=phone.states)


def test_flashplay_profiles(main, elf, app):
    main = main.read_bytes()
    original, rebuilt = (run(main, source) for source in images(elf, app))
    for kind, expected in original.items():
        require(rebuilt[kind] == expected, f"Flashplay profiles {kind}")
