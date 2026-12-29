"""Hold each control of the pad in turn and read the reports of an XInput host."""

from struct import pack

from board import packet
from machine import require
from test_diff_input_loop import TimedInputLoop, XINPUT_FEEDBACK

# The bits of the mask that Main sends: the four directions, then the buttons.
# Home is the last one that the pad reads, in bit 27.
UP, RIGHT, DOWN, LEFT = (1 << bit for bit in range(4))
MASK_BITS = 28
# Clockwise from up, then the two pairs that no pad can hold at once.
DIRECTIONS = (UP, UP | RIGHT, RIGHT, RIGHT | DOWN, DOWN, DOWN | LEFT, LEFT, LEFT | UP,
              UP | DOWN, LEFT | RIGHT)
# The report follows the sticks of the sample past the first 32 updates of the
# stick filter. A tick of XInput makes ten of them.
WARMUP = 5


def sample(mask, sticks=(128, 127, 128, 127), triggers=(0, 0)):
    return packet(0x24, pack("<5BIB12x2B", 75, *sticks, mask, 0, *triggers))


class Held(TimedInputLoop):
    def hold(self, request):
        require(self.transaction(request) == XINPUT_FEEDBACK, "Main exchange")
        return self.frame()


def run(image):
    host = Held(**image)
    host.begin(10)
    reports = [host.hold(sample(0)) for _ in range(WARMUP)]
    masks = [1 << bit for bit in range(MASK_BITS)] + list(DIRECTIONS)
    for mask in masks:
        reports.append(host.hold(sample(mask)))
    reports.append(host.hold(sample(0)))
    for sticks in ((0, 255, 0, 255), (255, 0, 255, 0), (1, 2, 254, 253), (128, 127, 128, 127)):
        reports.append(host.hold(sample(0, sticks)))
    for triggers in ((255, 0), (0, 255), (1, 254), (0, 0)):
        reports.append(host.hold(sample(0, triggers=triggers)))
    return reports


def test_xinput_controls(elf, app):
    original, rebuilt = run({"app": app}), run({"elf": elf})
    changed = {packets[0] for packets in original if packets}
    # Twelve buttons, eight directions and three positions of the sticks and
    # of the triggers each have a report of their own, and so does the rest.
    # The start of the session adds reports that are not counted here.
    require(len(changed) >= 12 + 8 + 3 + 3 + 1, f"Reports of the controls: {len(changed)}")
    for index, expected in enumerate(original):
        require(rebuilt[index] == expected, f"XInput reports of step {index}")
