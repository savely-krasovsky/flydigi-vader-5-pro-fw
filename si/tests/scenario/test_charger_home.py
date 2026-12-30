"""Press Home on a pad that only charges: no host has taken it on the cable.
Main has asked for the console, so the pad stores a request to pair with one
and resets itself."""

from arm_link import HOME, SWITCH, MainLink, images
from charge_cycle import wake
from machine import require
from test_arm_switch import cable_tick
from test_classic_link import AGAIN, after_reset, until_end, watch_end

# Frames with Home down for a short and for a long press, and frames after it.
SHORT, LONG, REST = 3, 12, 60
# The action that the pad stores for itself: to look for a new host.
PAIR = 1


class Charger:
    """Main with a pad that it has put on a cable which only charges."""

    def __init__(self, main, source, mode):
        self.link = link = MainLink(main, source)
        self.events = []

        def attach():
            si = link.si
            wake(si, True, True, full=False)
            for _ in range(11):
                cable_tick(si)
                self.events.extend(si.next_frame())

        link.start(mode, True, cable=attach)
        self.si = link.si
        watch_end(self.si)

    def frame(self, keys):
        si, link = self.si, self.link
        cable_tick(si)
        link.elapse()
        link.controls.sample(keys, (0, 0), None)
        link.poll()
        self.events.extend(si.next_frame())

    def hold(self, keys, frames):
        """How the pad ends these frames, if it ends them."""
        return until_end(lambda: self.frame(keys), frames)


def run(main, source, mode, press):
    charger = Charger(main, source, mode)
    end = charger.hold(HOME, press) or charger.hold(0, REST)
    si = charger.si
    stored = si.contents()
    # After the reset the pad reads its request, and looks for a console.
    again = after_reset(charger.link, True, AGAIN, (mode.si_mode, PAIR)) if end else None
    return dict(requests=si.requests, replies=charger.link.bus.replies, events=charger.events,
                nor=stored, end=end, again=again, later=charger.link.si.contents())


def test_charger_home(main, elf, app):
    main = main.read_bytes()
    factory, image = images(elf, app)
    stored, ends = {}, {}
    for press in (0, 1, SHORT, LONG):
        original = run(main, factory, SWITCH, press)
        rebuilt = run(main, image, SWITCH, press)
        for key, expected in original.items():
            require(rebuilt[key] == expected, f"Home on a charger for {press} frames: {key}")
        stored[press], ends[press] = original["nor"], original["end"]
    require(ends[0] is None and all(ends[press][0] == "reset" for press in ends if press),
            "A reset after each press, and none without one")
    require(stored[0] != stored[1] == stored[SHORT] == stored[LONG],
            "The same request whatever the length of the press")
