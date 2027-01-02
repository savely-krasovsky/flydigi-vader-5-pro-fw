"""What a Classic host does to a link after it is up: transactions on the
control channel, and the reasons that it gives when it leaves."""

from struct import pack

from arm_link import BLUETOOTH, HOME, SWITCH, images, processor
from board import packet
from boot_contract import prepare_loader
from charge_cycle import wake
from charging import DETECT, LDO5V, LVCMP
from machine import require
from nor import MAPPED
from power_cycle import SupplyOff
from test_arm_classic import ACL, LMP, Classic, channel, signal, word
from test_arm_switch import cable_tick
from test_diff_classic_clock import CLOCK, STATE

# The channel for HID control at the SI and at the host.
CONTROL, HOST_CONTROL = 0x40, 0x50
# Transactions of the control channel.
GET_INPUT, GET_FEATURE, SET_PROTOCOL, UNPLUG, OUTPUT = 0x41, 0x43, 0x71, 0x15, 0xA2
BATTERY_REPORT = 4
# Link manager messages.
ACCEPTED, DETACH, SNIFF, UNSNIFF = 3, 7, 23, 24
# Reasons of a detach. The controller of the SI hands a silent host on to its
# own host as a lost connection.
USER, POWER_OFF, LOCAL_HOST, SILENT, REFUSED = 0x13, 0x15, 0x16, 0x22, 0x05
# The other ways in which a host leaves: it unplugs the virtual cable, or
# closes the control channel.
UNPLUGS, CLOSES = "unplugs", "closes"
# The host stays, and Main selects the cable, without a supply on it and with one.
WIRED, CHARGED = "wired", "charged"
# The command of Main that selects an output, and the output on the cable.
SELECT, GROUP_WIRED = 0x20, 5
SUPPLY_FRAMES = 120
# Frames of a pad that has started again after its reset.
AGAIN = 60
# The press of Home that makes the pad on the cable reset itself, and one
# that it takes for a long one, in frames.
SHORT, LONG = 5, 300
# Exchanges in sniff mode: enough for reports at the slowest pace.
SNIFFING = 40
# Frames that the SI is given after the link has gone.
REST = 150


class Link(Classic):
    def check_input(self, packet):
        """A handshake takes the bank of a report, which then leaves a frame
        late. The two images vouch for each other."""


def detach(reason):
    return bytes((DETACH << 1, reason))


def transactions(radio):
    """Requests on the control channel. The SI answers each but the last
    with a handshake."""
    send = radio.exchange
    for request in (bytes((GET_INPUT, BATTERY_REPORT)), bytes((GET_INPUT, 1)),
                    bytes((GET_FEATURE, BATTERY_REPORT)), bytes((SET_PROTOCOL,)),
                    bytes((OUTPUT, 1, 0))):
        send(channel(CONTROL, request), llid=ACL)
        for _ in range(3):
            send()


def sniff(radio, intervals):
    """The host puts the link into sniff mode and takes it out again. On a
    console the interval between two anchors sets the pace of the reports."""
    send = radio.exchange
    for interval in intervals:
        send(bytes((SNIFF << 1,)) + pack("<BHHHH", 0, 0, interval, 2, 0))
        require((LMP, bytes((ACCEPTED << 1, SNIFF))) in exchanges(radio, SNIFFING),
                "Sniff accepted")
        send(bytes((UNSNIFF << 1,)))
        require((LMP, bytes((ACCEPTED << 1, UNSNIFF))) in exchanges(radio, 6), "Unsniff accepted")


def exchanges(radio, count):
    """What the SI sends in the next exchanges."""
    sent = []
    for _ in range(count):
        radio.exchange()
        sent.extend(radio.transfers[-1])
    return sent


class Reset(Exception):
    """The pad has asked its power manager for a reset."""


def watch_end(si):
    """Stop the pad where it goes to reset itself or to cut its supply. What
    it writes to do either belongs to its drivers and is not played."""
    def reset(*_):
        raise Reset

    def cut(*_):
        raise SupplyOff
    si.observe_call("p33_soft_reset", reset)
    si.observe_call("shutdown_power_off", cut)


def until_end(step, frames):
    """Take a step that many times. Which end the pad took and at which step,
    if it took one."""
    for frame in range(frames):
        try:
            step()
        except Reset:
            return "reset", frame
        except SupplyOff:
            return "off", frame
    return None


def after_reset(link, supplied, frames, request=(None, None), press=0):
    """The pad starts again as after the reset that it asked for: only what
    it has stored is left. The request is the mode and the action that it has
    stored for itself, if any. Home is down for the first frames, as many as
    press says. What the pad tells its controller on the way up, what the
    frames after that give out, and how it ends them if it does."""
    old = link.si
    link.bus.si = link.si = si = processor(link.source)
    si.requests = old.requests
    si.store(MAPPED, old.contents())
    if supplied:
        for register in (LDO5V, LVCMP):
            si.p33.regs[register] = si.p33.regs.get(register, 0) | DETECT
    prepare_loader(si)
    si.dispatch(True, None, oscillator_saved=False)
    events = [si.start_host(*request)]
    watch_end(si)
    count = 0

    def frame():
        nonlocal count
        if supplied:
            cable_tick(si)
        link.elapse()
        link.controls.sample(HOME if count < press else 0, (0, 0), None)
        count += 1
        link.poll()
        events.append(si.next_frame())
    return events, until_end(frame, frames)


def rest(radio, exchange):
    """The frames after the host has left, and how the pad ends them."""
    si = radio.si
    watch_end(si)
    now = si.regs[CLOCK]
    si.reads[CLOCK] = list(range(now, now + 4*REST))

    def frame():
        if exchange and word(si, STATE) != si.at(STATE):
            radio.exchange()
        else:
            radio.tick()
    return until_end(frame, REST)


def run(main, source, mode, leave, press=0):
    radio = Link(main, source, mode, None)
    si = radio.si
    radio.connect(False)
    radio.hid()
    transactions(radio)
    sniff(radio, (8, 14, 16, 24, 26) if mode == SWITCH else (16,))
    if leave == UNPLUGS:
        radio.exchange(channel(CONTROL, bytes((UNPLUG,))), llid=ACL)
    elif leave in (WIRED, CHARGED):
        # Main asks for the cable. The pad obeys only when it has a supply.
        if leave == CHARGED:
            wake(si, True, True, full=False)
            # The pad takes the supply for present after some ticks of its timer.
            for _ in range(SUPPLY_FRAMES):
                cable_tick(si)
                radio.exchange()
        si.transaction(packet(SELECT, bytes((GROUP_WIRED, 0))))
    elif leave == CLOSES:
        radio.exchange(signal(6, 9, CONTROL, HOST_CONTROL), llid=ACL)
    else:
        radio.exchange(detach(leave))
    off = rest(radio, leave in (UNPLUGS, CLOSES, WIRED, CHARGED))
    stored = si.contents()
    # After its reset the pad is one that waits on the cable.
    again = None
    if leave == CHARGED:
        again = after_reset(radio.link, True, AGAIN + press, press=press)
    return dict(requests=si.requests, replies=radio.link.bus.replies, events=radio.events,
                radio=radio.transfers, nor=stored, off=off, again=again,
                later=radio.link.si.contents())


def test_classic_link(main, elf, app):
    main = main.read_bytes()
    factory, image = images(elf, app)
    for mode, leave in ((BLUETOOTH, POWER_OFF), (BLUETOOTH, LOCAL_HOST), (BLUETOOTH, SILENT),
                        (BLUETOOTH, REFUSED), (BLUETOOTH, UNPLUGS), (BLUETOOTH, CLOSES),
                        (BLUETOOTH, WIRED), (BLUETOOTH, CHARGED),
                        (SWITCH, USER), (SWITCH, POWER_OFF), (SWITCH, CLOSES), (SWITCH, CHARGED)):
        original = run(main, factory, mode, leave)
        rebuilt = run(main, image, mode, leave)
        for key, expected in original.items():
            require(rebuilt[key] == expected, f"Classic link {key} {mode.mode} {leave}")
    # Home on the pad that waits on the cable after its reset. Main sees the
    # key as well and selects the output anew after a longer press, so that
    # the pad goes on the air without a reset. A press that Main lets pass
    # makes the pad store a request and reset itself.
    ends = {}
    for mode, press in ((BLUETOOTH, SHORT - 1), (BLUETOOTH, SHORT), (BLUETOOTH, SHORT + 1),
                        (SWITCH, SHORT), (SWITCH, LONG)):
        original = run(main, factory, mode, CHARGED, press)
        rebuilt = run(main, image, mode, CHARGED, press)
        for key, expected in original.items():
            require(rebuilt[key] == expected, f"Home after the reset {key} {mode.mode} {press}")
        ends[mode, press] = original["again"][1]
    require(ends[BLUETOOTH, SHORT - 1] is None and ends[BLUETOOTH, SHORT + 1] is None and
            ends[SWITCH, LONG] is None and
            ends[BLUETOOTH, SHORT][0] == ends[SWITCH, SHORT][0] == "reset",
            "A reset only for the short press")
