"""Classic radio arbitration, including connection and scan coexistence."""

from itertools import product

from addresses import at, field
from baseband import LINK
from board import controller
from machine import require
from test_diff_classic_clock import CLOCK, SLOTS, STATE, ClassicPort, fire, setup
from test_diff_le import LePair

TIMER = at("runtime", "activity_timer")
HEAD = at("runtime", "activities")
CURRENT = at("current_activity")
OPS, START, STOP = LINK + 256, 0x1DF6200, 0x1DF6300
ENTRY = field("RadioActivity.entry")
TIMERS_USED = at("baseband", "timers_used")
WINDOWS = ((TIMER, 1), (HEAD, 8), (CURRENT, 4), (LINK, 264))


def define(cpu, address, profile, kind, priority=3, quota=2):
    cpu.write(address, "6B3H4I", profile, 3, 7, quota, priority, 8,
              kind, 43, 57, 0, 0, 0, OPS)


def test_activity(elf, app):
    pair = LePair(elf, app, WINDOWS, ClassicPort)
    for cpu in pair.both:
        require(cpu.read(TIMER, "B") == (255,), "No activity timer at reset")
        require(cpu.read(HEAD, "II") == (cpu.at(HEAD),) * 2, "Empty activity queue at reset")
    # Select both new and already scheduled activities. A second link
    # changes the slot assignment, as does a simultaneous TWS scan.
    groups = ((), (1, 2, 4), (32,), (32, 2, 4), (32, 64), (128,), (128, 4),
              (32, 32), (32, 128), (128, 32), (64,), (64, 32, 2), (2, 32, 1))
    for group, profile, peer in product(groups, range(3), range(3)):
        for kind in (1, 2, 4, 8, 16, 32, 64, 128, 256, 1024, None):
            if kind is None and not group:
                continue
            address = LINK if kind is None else LINK + 160
            for cpu in pair.both:
                entries = [HEAD]
                for i, role in enumerate(group):
                    item = LINK + 32*i
                    define(cpu, item, peer, role)
                    entries.append(item + ENTRY)
                for i, entry in enumerate(entries):
                    cpu.write(entry, "II", entries[(i+1) % len(entries)], entries[i-1])
                if kind is not None:
                    define(cpu, address, profile, kind)
                else:
                    cpu.write(address, "B", profile)
                    cpu.write(address + field("RadioActivity.default_slots"), "H",
                              0 if not peer else 57)
            try:
                pair.call("activity_adjust", address)
            except AssertionError as error:
                raise AssertionError((group, profile, peer, kind)) from error
    return pair.results()


def bind(cpu):
    def start(item, *_):
        cpu.events.append(("start", item))

    def stop(item, *_):
        cpu.events.append(("stop", item))
        return cpu.stop_delay

    cpu.stop_delay = 0
    cpu.write(OPS, "II", START, STOP)
    cpu.hook(START, start)
    cpu.hook(STOP, stop)


# The baseband uses eight physical slots. A released timer retains the
# last context and handler until the scheduler reuses it.
SLOT_HANDLERS = (
    "activity_schedule",
    "idle_timeout",
    "lmp_role_timeout",
    "lmp_switch_prepare",
    "lmp_switch_schedule",
    "lmp_switch_begin",
    "radio_coexistence",
    "afh_timeout",
    "radio_voice_retry",
    "radio_voice_tick",
    "radio_voice_anchor",
    "sniff_begin",
    "sniff_sleep",
    "sniff_prepare",
    "sniff_listen",
    "sniff_wake",
    "tws_timeout",
)


def watch_slot_timers(pair):
    for slot in range(8):
        handler = at("baseband", f"timers[{slot}].handler")
        for symbol in SLOT_HANDLERS:
            pair.bind_pointer(handler, symbol)


def test_schedule(elf, app):
    pair = setup(elf, app)
    watch_slot_timers(pair)
    pair.windows += WINDOWS
    items = [LINK + 32*i for i in range(4)]
    for cpu in pair.both:
        bind(cpu)
        for item, kind, priority in zip(items, (4, 2, 32, 32), (2, 2, 4, 3)):
            define(cpu, item, 1, kind, priority)
        cpu.write(TIMERS_USED, "B", 3)

    def call(name, *args):
        pair.call(name, *args)
        require(pair.factory.events == pair.rebuilt.events, name)

    for item in items:
        for _ in range(2):
            call("activity_add", item)
    require(pair.factory.read(TIMER, "B") == (2,), "Free slot timer")
    for tick in range(24):
        fire(pair, 100*tick, 4)
    for cpu in pair.both:
        cpu.regs[CLOCK] = 3000
        cpu.stop_delay = 7
    chosen = pair.factory.read(CURRENT, "I")[0]
    other = next(item for item in items if item != chosen)
    call("activity_run", other)
    require(pair.factory.regs[SLOTS+12] == 3007, "Busy radio defers the switch")
    for cpu in pair.both:
        cpu.stop_delay = 0
    call("activity_run", other)
    # A forced run of the current owner only renews its window.
    accounting = other + field("RadioActivity.runs")
    charged = pair.factory.read(accounting, "4B")
    for cpu in pair.both:
        cpu.regs[CLOCK] += 1
    call("activity_run", other)
    require(pair.factory.regs[SLOTS+12] ==
            3001 + pair.factory.read(other + field("RadioActivity.slots"), "H")[0],
            "Rearm the active window")
    require(not pair.factory.events and pair.factory.read(accounting, "4B") == charged,
            "No owner switch or credit charge on renewal")
    call("activity_run_for", other, 83)
    require(pair.factory.regs[SLOTS+12] == 3084, "Forced window")
    first, second = items[2:]
    for current, peer in ((first, second), (second, first)):
        call("activity_run", current)
        call("activity_run_others", current, 21)
        require(pair.factory.read(CURRENT, "I") == (peer,), "Yield to the other ACL link")
        require(pair.factory.regs[SLOTS+12] == 3022, "Override the peer's normal window")
    for item in items:
        call("activity_enable", item, 0)
    fire(pair, 4000, 4)
    require(pair.factory.regs[SLOTS+12] == 4008, "All activities paused")
    for item in items:
        call("activity_enable", item, 1)
    fire(pair, 4010, 4)
    call("activity_restart")
    fire(pair, 4020, 4)
    for item in reversed(items):
        call("activity_remove", item)
    require(pair.factory.read(TIMER, "B") == (255,), "Released slot timer")
    require(pair.factory.read(TIMERS_USED, "B") == (3,), "Timer ownership")
    return pair.results()


IDLE = controller("radio_idle_active")
IDLE_ACTIVITY = controller("radio_idle")
UNTIL = controller("radio_idle_until")


def watch_idle(pair):
    watch_slot_timers(pair)
    ops = pair.bind_pointer(controller("radio_idle.ops"), "idle_ops")
    pair.bind_pointer(at("idle_ops"), "idle_start")
    pair.bind_pointer(at("idle_ops", "stop"), "idle_stop")
    pair.windows += (*WINDOWS, (at("idle_timer"), 1), (UNTIL, 4), (IDLE, 32), (ops, 8))


def test_idle(elf, app):
    pair = setup(elf, app)
    watch_idle(pair)
    # Active links and outgoing operations exclude the idle activity.
    for cpu in pair.both:
        cpu.write(STATE, "II", LINK, LINK)
        cpu.write(LINK, "II", STATE, STATE)
        cpu.write(LINK + field("RadioLink.frame"), "I", LINK+512)
    pair.call("radio_idle_enable")
    require(not pair.factory.load(IDLE, 1)[0], "Active link")
    other = LINK + 320
    for kind in (8, 16, 256, 512, 1024):
        for cpu in pair.both:
            cpu.write(LINK + field("RadioLink.mode_flags"), "B", 2)
            define(cpu, other, 1, kind)
            cpu.write(HEAD, "II", other + ENTRY, other + ENTRY)
            cpu.write(other + ENTRY, "II", HEAD, HEAD)
        pair.call("radio_idle_enable")
        require(not pair.factory.load(IDLE, 1)[0], "Busy radio")
    for cpu in pair.both:
        cpu.write(HEAD, "II", HEAD, HEAD)

    # Start paging as the second critical section is entered.
    for cpu in pair.both:
        define(cpu, other, 1, 16)
        cpu.locks = 0

        def publish(*_, cpu=cpu):
            cpu.locks += 1
            if cpu.locks == 2:
                cpu.write(HEAD, "II", other + ENTRY, other + ENTRY)
                cpu.write(other + ENTRY, "II", HEAD, HEAD)

        cpu.observe_call("local_irq_disable", publish)
    pair.call("radio_idle_enable")
    for cpu in pair.both:
        require(cpu.locks == 2 and cpu.read(IDLE, "B") == (0,), "Paging prevents idle")
        cpu.write(HEAD, "II", HEAD, HEAD)

    for now, end in ((20, 0), (10, 74), (10, 75), (100, 80),
                     (0x7fffffe, 1), (0x8000000-330, 0), (0x7fffffe, 0)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
        pair.call("radio_idle_set_deadline", end)
        for _ in range(2):
            pair.call("radio_idle_enable")
        require(pair.factory.read(CURRENT, "I") == (IDLE_ACTIVITY,), "Idle owner")
        if not end or end-now > 64:
            require(pair.factory.regs[SLOTS] == 3, "Sleep and rotation timers")
            fire(pair, (now+8) & 0x7ffffff, 2)
        else:
            require(pair.factory.regs[SLOTS] == 1, "Short idle window")
        pair.call("radio_idle_disable")
    pair.call("radio_idle_set_deadline", 0)
    pair.call("radio_idle_enable")
    pair.call("radio_idle_disable")
    fire(pair, 101, 2)
    require(pair.factory.read(at("baseband", "power.deadline"), "I") == (0,), "Late idle callback")
    for enabled, now, delay in product((0, 1), (0, 0x7fffffe), (0, 1, 2, 3, 200)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(at("baseband", "power.state"), "B", enabled)
        pair.call("classic_request_sleep", delay)
    return pair.results()
