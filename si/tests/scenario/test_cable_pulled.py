"""Pull the cable out of a pad that a Switch console holds on it, and see
what the pad does next: it resets itself, powers down or goes on the air."""

from struct import pack

from arm_link import SWITCH, images
from charge_cycle import wake
from machine import require
from test_classic_link import AGAIN, after_reset, until_end, watch_end
from test_switch_cable import Cable, asleep, handshake, pairing, saved, tool

GET_DESCRIPTOR, DEVICE = 6, 0x100

# The action that the pad stores for itself: to go back to its host.
CONNECT = 3
# Frames that the pad is given after the cable has gone.
REST = 200


def nothing(cable):
    pass


def head(cable):
    """A host that asks for the first eight bytes of the device descriptor,
    as a computer does and a console does not."""
    cable.pulse(setup=pack("<BBHHH", 0x80, GET_DESCRIPTOR, DEVICE, 0, 8))
    for _ in range(4):
        cable.pulse()
    cable.frame()


def computer(cable):
    pairing(cable)
    head(cable)


def computer_tool(cable):
    tool(cable)
    head(cable)


def pull(cable):
    """The supply goes. How the pad ends the frames after that."""
    si = cable.si
    watch_end(si)
    wake(si, False, False, full=False)
    return until_end(cable.frame, REST)


def run(main, source, before):
    cable = Cable(main, source)
    before(cable)
    end = pull(cable)
    si = cable.si
    # Only the tool leaves the record of the colors, which differs by the compiler.
    colors = before is computer_tool
    nor = saved(si.contents()) if colors else si.contents()
    # After a reset the pad goes back to the console over the air. The start
    # after the tool of the vendor is not followed here.
    again = None
    if before in (nothing, pairing):
        again = after_reset(cable.link, False, AGAIN, (SWITCH.si_mode, CONNECT))
    later = cable.link.si.contents()
    return dict(requests=si.requests, replies=cable.link.bus.replies, control=cable.control,
                reports=cable.reports, events=cable.events, states=cable.states,
                nor=nor, end=end, again=again, later=saved(later) if colors else later)


def test_cable_pulled(main, elf, app):
    main = main.read_bytes()
    factory, image = images(elf, app)
    ends = {}
    for before in (nothing, pairing, asleep, handshake, computer, computer_tool):
        original = run(main, factory, before)
        rebuilt = run(main, image, before)
        for key, expected in original.items():
            require(rebuilt[key] == expected, f"Cable pulled after {before.__name__}: {key}")
        ends[before] = original["end"]
    # A console that the pad knows gets it back over the air after a reset. A
    # console that sleeps, or one that has asked the pad to leave, lets it
    # power down. A computer is left without a reset, unless the tool of the
    # vendor has talked to the pad.
    require(ends[nothing][0] == ends[pairing][0] == ends[computer_tool][0] == "reset" and
            ends[asleep][0] == ends[handshake][0] == "off" and ends[computer] is None,
            "What the pad does without its cable")
