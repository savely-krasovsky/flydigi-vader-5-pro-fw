"""Classic radio arbitration, including connection and scan coexistence."""

from itertools import product

from baseband import LINK
from diff_classic_clock import CLOCK, SLOTS, STATE, ClassicPort, fire, setup
from diff_le import LePair
from machine import require

TIMER, HEAD, CURRENT = 0x2961, 0x2988, 0x6EC0
OPS, START, STOP = LINK + 256, 0x1DF6200, 0x1DF6300
WINDOWS = ((TIMER, 1), (HEAD, 8), (CURRENT, 4), (LINK, 264))


def define(cpu, address, profile, kind, priority=3, quota=2):
    cpu.write(address, "6B3H4I", profile, 3, 7, quota, priority, 8,
              kind, 43, 57, 0, 0, 0, OPS)


def compare(elf, app):
    pair = LePair(elf, app, WINDOWS, ClassicPort)
    for cpu in pair.both:
        require(cpu.read(TIMER, "B") == (255,), "No activity timer at reset")
        require(cpu.read(HEAD, "II") == (HEAD, HEAD), "Empty activity queue at reset")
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
                    entries.append(item + 16)
                for i, entry in enumerate(entries):
                    cpu.write(entry, "II", entries[(i+1) % len(entries)], entries[i-1])
                if kind is not None:
                    define(cpu, address, profile, kind)
                else:
                    cpu.write(address, "B", profile)
                    cpu.write(address+10, "H", 0 if not peer else 57)
            try:
                pair.call("activity_adjust", 0x1E04AA8, address)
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
    (0x1E04C80, "activity_schedule"),
    (0x1E0EF2E, "idle_timeout"),
    (0x1E1E936, "lmp_role_timeout"),
    (0x1E1EF40, "lmp_switch_prepare"),
    (0x1E1EF70, "lmp_switch_schedule"),
    (0x1E1F01E, "lmp_switch_begin"),
    (0x1E25A98, "radio_coexistence"),
    (0x1E25DC4, "afh_timeout"),
    (0x1E25E94, "radio_voice_retry"),
    (0x1E2605A, "radio_voice_tick"),
    (0x1E2633A, "radio_voice_anchor"),
    (0x1E26E00, "sniff_begin"),
    (0x1E26FFE, "sniff_sleep"),
    (0x1E270E6, "sniff_prepare"),
    (0x1E2710A, "sniff_listen"),
    (0x1E27190, "sniff_wake"),
    (0x1E28A3A, "tws_timeout"),
)


def watch_slot_timers(pair):
    for slot in range(8):
        handler = STATE+16+slot*8+4
        for original, symbol in SLOT_HANDLERS:
            pair.bind_pointer(handler, original, symbol)


def compare_schedule(elf, app):
    pair = setup(elf, app)
    watch_slot_timers(pair)
    pair.windows += WINDOWS
    items = [LINK + 32*i for i in range(4)]
    for cpu in pair.both:
        bind(cpu)
        for item, kind, priority in zip(items, (4, 2, 32, 32), (2, 2, 4, 3)):
            define(cpu, item, 1, kind, priority)
        cpu.write(STATE+96, "B", 3)

    def call(name, address, *args):
        pair.call(name, address, *args)
        require(pair.factory.events == pair.rebuilt.events, name)

    for item in items:
        for _ in range(2):
            call("activity_add", 0x1E04E50, item)
    require(pair.factory.read(TIMER, "B") == (2,), "Free slot timer")
    for tick in range(24):
        fire(pair, 100*tick, 4)
    for cpu in pair.both:
        cpu.regs[CLOCK] = 3000
        cpu.stop_delay = 7
    chosen = pair.factory.read(CURRENT, "I")[0]
    other = next(item for item in items if item != chosen)
    call("activity_run", 0x1E0EBA2, other)
    require(pair.factory.regs[SLOTS+12] == 3007, "Busy radio defers the switch")
    for cpu in pair.both:
        cpu.stop_delay = 0
    call("activity_run", 0x1E0EBA2, other)
    # A forced run of the current owner only renews its window.
    accounting = pair.factory.read(other+2, "4B")
    for cpu in pair.both:
        cpu.regs[CLOCK] += 1
    call("activity_run", 0x1E0EBA2, other)
    require(pair.factory.regs[SLOTS+12] == 3001 + pair.factory.read(other+8, "H")[0],
            "Rearm the active window")
    require(not pair.factory.events and pair.factory.read(other+2, "4B") == accounting,
            "No owner switch or credit charge on renewal")
    call("activity_run_for", 0x1E0EBB6, other, 83)
    require(pair.factory.regs[SLOTS+12] == 3084, "Forced window")
    first, second = items[2:]
    for current, peer in ((first, second), (second, first)):
        call("activity_run", 0x1E0EBA2, current)
        call("activity_run_others", 0x1E0EC20, current, 21)
        require(pair.factory.read(CURRENT, "I") == (peer,), "Yield to the other ACL link")
        require(pair.factory.regs[SLOTS+12] == 3022, "Override the peer's normal window")
    for item in items:
        call("activity_enable", 0x1E0EB86, item, 0)
    fire(pair, 4000, 4)
    require(pair.factory.regs[SLOTS+12] == 4008, "All activities paused")
    for item in items:
        call("activity_enable", 0x1E0EB86, item, 1)
    fire(pair, 4010, 4)
    call("activity_restart", 0x1E0EB44)
    fire(pair, 4020, 4)
    for item in reversed(items):
        call("activity_remove", 0x1E0EC00, item)
    require(pair.factory.read(TIMER, "B") == (255,), "Released slot timer")
    require(pair.factory.read(STATE+96, "B") == (3,), "Timer ownership")
    return pair.results()

IDLE = 0x7310 + 1184
UNTIL = 0x7310 + 416


def watch_idle(pair):
    watch_slot_timers(pair)
    ops = pair.bind_pointer(IDLE+4+24, 0x1E144B0, "idle_ops")
    pair.bind_pointer(ops.original, 0x1E0EF62, "idle_start")
    pair.bind_pointer(ops.original+4, 0x1E0EFCA, "idle_stop")
    pair.windows += (*WINDOWS, (0x2954, 1), (UNTIL, 4), (IDLE, 32), (ops, 8))


def compare_idle(elf, app):
    pair = setup(elf, app)
    watch_idle(pair)
    # Active links and outgoing operations exclude the idle activity.
    for cpu in pair.both:
        cpu.write(STATE, "II", LINK, LINK)
        cpu.write(LINK, "II", STATE, STATE)
        cpu.write(LINK+228, "I", LINK+512)
    pair.call("radio_idle_enable", 0x1E21FF2)
    require(not pair.factory.load(IDLE, 1)[0], "Active link")
    for kind in (8, 16, 256, 512, 1024):
        for cpu in pair.both:
            cpu.write(LINK+43, "B", 2)
            define(cpu, LINK+320, 1, kind)
            cpu.write(HEAD, "II", LINK+336, LINK+336)
            cpu.write(LINK+336, "II", HEAD, HEAD)
        pair.call("radio_idle_enable", 0x1E21FF2)
        require(not pair.factory.load(IDLE, 1)[0], "Busy radio")
    for cpu in pair.both:
        cpu.write(HEAD, "II", HEAD, HEAD)

    # Start paging as the second critical section is entered.
    for cpu in pair.both:
        define(cpu, LINK+320, 1, 16)
        cpu.locks = 0

        def publish(*_, cpu=cpu):
            cpu.locks += 1
            if cpu.locks == 2:
                cpu.write(HEAD, "II", LINK+336, LINK+336)
                cpu.write(LINK+336, "II", HEAD, HEAD)

        cpu.observe_call(cpu.symbols.get("interrupt_lock", 0xD5E), publish)
    pair.call("radio_idle_enable", 0x1E21FF2)
    for cpu in pair.both:
        require(cpu.locks == 2 and cpu.read(IDLE, "B") == (0,), "Paging prevents idle")
        cpu.write(HEAD, "II", HEAD, HEAD)

    for now, end in ((20, 0), (10, 74), (10, 75), (100, 80),
                     (0x7fffffe, 1), (0x8000000-330, 0), (0x7fffffe, 0)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
        pair.call("radio_idle_set_deadline", 0x1E0EB6E, end)
        for _ in range(2):
            pair.call("radio_idle_enable", 0x1E21FF2)
        require(pair.factory.read(CURRENT, "I") == (IDLE+4,), "Idle owner")
        if not end or end-now > 64:
            require(pair.factory.regs[SLOTS] == 3, "Sleep and rotation timers")
            fire(pair, (now+8) & 0x7ffffff, 2)
        else:
            require(pair.factory.regs[SLOTS] == 1, "Short idle window")
        pair.call("radio_idle_disable", 0x1E04DBE)
    pair.call("radio_idle_set_deadline", 0x1E0EB6E, 0)
    pair.call("radio_idle_enable", 0x1E21FF2)
    pair.call("radio_idle_disable", 0x1E04DBE)
    fire(pair, 101, 2)
    require(pair.factory.read(STATE+84, "I") == (0,), "Late idle callback")
    for enabled, now, delay in product((0, 1), (0, 0x7fffffe), (0, 1, 2, 3, 200)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(STATE+92, "B", enabled)
        pair.call("classic_request_sleep", 0x1E26DB8, delay)
    return pair.results()
