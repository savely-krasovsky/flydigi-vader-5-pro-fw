"""Classic clock latching, supervision and the eight slot timers."""

from addresses import at, field, size
from baseband import LINK, FRAME
from machine import require
from test_diff_le import LePair, LePort, radio_pair
from test_diff_radio import CONFIG

STATE, SLOTS = at("baseband"), 0x1CFD40
LATCH, CLOCK, PHASE = 0x1C001C, 0x1C0020, 0x1C0024
IRQ, CALLBACK, MESSAGE = 28, 0x1DF6000, 0x7200
WINDOWS = ((STATE, size("Baseband")), (at("classic_rx_resumed"), size("classic_rx_resumed")),
           (LINK, 1024), (CONFIG, size("radio_config")), (MESSAGE, 80))


class ClassicPort(LePort):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update({LATCH: 0, CLOCK: 0, PHASE: 0})
        self.regs.update(dict.fromkeys(range(SLOTS, SLOTS+36, 4), 0))
        self.latching = 0
        if self.split_startup:
            self.hook(CALLBACK, lambda context, *_: self.events.append(context))

    def mmio(self, address, width, write, value):
        if address not in (LATCH, CLOCK, PHASE) and not SLOTS <= address < SLOTS+36:
            return super().mmio(address, width, write, value)
        require(width == 4, "Classic clock register width")
        if address == LATCH and write:
            self.latching = 2
        if address == LATCH and not write:
            self.regs[LATCH] = int(self.latching > 0)
            self.latching -= 1
        if not write:
            value = self.regs[address]
        elif address == SLOTS:
            pending = (self.regs[SLOTS] >> 16) & ~(value >> 8)
            self.regs[SLOTS] = (pending << 16) | (value & 255)
        else:
            self.regs[address] = value
        self.accesses.append((address, write, value))
        return value


def test_classic_clock(elf, app):
    pair = LePair(elf, app, WINDOWS, ClassicPort)
    for now in (0, 1, 0xfffe, 0x41eb000, 0x7fffffe, 0x7ffffff):
        for cpu in pair.both:
            cpu.regs[CLOCK], cpu.regs[PHASE] = now, now & 1023
        pair.call("classic_clock", result=True)
        pair.call("classic_bit_clock", result=True)
        for delta in (-5, -2, -1, 0, 1, 2, 3, 0x41eafff, 0x41eb000, 0x41eb001):
            other = (now+delta) & 0x7ffffff
            pair.call("classic_clock_ahead", other, now, result=True)
            pair.call("classic_clock_elapsed", other, now, result=True)
    for mask in range(256):
        for cpu in pair.both:
            cpu.write(at("baseband", "addresses"), "B", mask)
            cpu.write(at("baseband", "timers_used"), "B", mask)
        address = pair.call("radio_allocate_address", result=True)
        expected = next((i for i in range(1, 8) if not mask & 1 << i), mask)
        require(address == expected, "LT_ADDR selection")
        if mask != 255:
            index = pair.call("slot_timer_allocate", result=True)
            require(index == next(i for i in range(8) if not mask & 1 << i), "Timer selection")

    for limit in (0, 5, 9, 15):
        for relative in range(2):
            for level in range(-128, 128):
                for cpu in pair.both:
                    cpu.write(CONFIG, "H", limit)
                    cpu.write(LINK + field("RadioLink.frame"), "I", FRAME)
                    cpu.write(LINK + field("RadioLink.power"), "B", 4)
                status = pair.call("radio_set_power", LINK, relative,
                                   level & 0xffffffff, result=True)
                requested = (level + relative*4 + 128) % 256 - 128
                selected = min(max(requested, 0), 9, limit)
                require(pair.factory.read(LINK + field("RadioLink.power"), "b") == (selected,),
                        "Link power level")
                # The configured ceiling takes precedence even over a negative request.
                expected = 2 if selected == limit or requested > 9 else int(requested < 0)
                require(status == expected, "Power limit status")
    return pair.results()


def setup(elf, app):
    pair = radio_pair(elf, app, ClassicPort)
    pair.windows += WINDOWS
    for cpu in pair.both:
        cpu.write(STATE, "II", STATE, STATE)
        cpu.call(cpu.symbols["interrupt_register"], IRQ, 2,
                 cpu.symbols["classic_clock_irq"])
    return pair


def fire(pair, now, pending):
    for cpu in pair.both:
        cpu.regs[CLOCK] = now
        cpu.regs[SLOTS] |= pending << 16
        cpu.events.clear()
        cpu.interrupt(IRQ, budget=30000)
    pair.check("Classic clock interrupt")
    require(pair.factory.events == pair.rebuilt.events, "Slot timer callbacks")
    return pair.factory.events.copy()


def test_irq(elf, app):
    pair = setup(elf, app)
    for index in range(8):
        require(index == pair.call("slot_timer_allocate", result=True), "Timer index")
        callback = CALLBACK | (index & 1)
        pair.call("slot_timer_schedule", index, callback, LINK+index, 21, 65526)
        require(pair.factory.regs[SLOTS+4+4*index] == 65547, "Explicit timer start")
        pair.call("slot_timer_disable", index)
        for cpu in pair.both:
            cpu.regs[CLOCK] = 0x7fffffe
        pair.call("slot_timer_set", index, callback, LINK+index, 30)
        pair.call("slot_timer_reset", index, 3)
        require(pair.factory.regs[SLOTS+4+4*index] == 0x8000001, "Native slot deadline")
    require(fire(pair, 1, 0xaa) == [LINK+i for i in range(1, 8, 2)], "Release-on-fire timers")
    require(pair.factory.read(at("baseband", "timers_used"), "B") == (0x55,), "Reserved timer mask")
    require(fire(pair, 2, 0xff) == [LINK+i for i in range(0, 8, 2)], "Repeated flags")
    require(not fire(pair, 3, 0xff), "Disabled timers")
    for index in range(8):
        pair.call("slot_timer_release", index)
    require(pair.factory.read(at("baseband", "timers_used"), "B") == (0,), "Slot timer leaked")

    # Replace both callbacks in flight, changing the one-shot tag in
    # opposite directions. A null callback leaves its slot reserved.
    for cpu in pair.both:
        def replace(index, *_, cpu=cpu):
            cpu.events.append(index)
            cpu.write(at("baseband", "timers[0].handler")+8*index, "I", CALLBACK | (index ^ 1))

        cpu.hook(CALLBACK+4, replace)
    for index, callback in enumerate((CALLBACK+4, CALLBACK+5, 0)):
        require(pair.call("slot_timer_allocate", result=True) == index, "Timer reuse")
        pair.call("slot_timer_schedule", index, callback, index, 1, 3)
    require(fire(pair, 4, 7) == [0, 1], "Only armed handlers are called")
    require(pair.factory.read(at("baseband", "timers_used"), "B") == (6,),
            "Release uses the replacement tag")
    return pair.results()


def test_supervision(elf, app):
    pair = setup(elf, app)
    pair.call("mailbox_init")
    pair.call("task_launch", 0x1DF0000, pair.address("controller_name"),
              budget=20000)
    pair.call("list_add_tail", LINK, STATE)
    for cpu in pair.both:
        cpu.write(CONFIG, "H", 7)
        cpu.write(LINK + field("RadioLink.frame"), "I", FRAME)
    for sniff in (0, 2):
        for cpu in pair.both:
            cpu.write(at("baseband", "power.deadline"), "I", 42000)
            cpu.write(LINK + field("RadioLink.mode_flags"), "B", sniff)
            cpu.write(LINK + field("RadioLink.supervision_timeout"), "HI", 2000, 0x7ffff00)
            cpu.write(LINK + field("RadioLink.power"), "B", 1)
        deadline = 2000 + (6400 if sniff else 0)
        for elapsed in (998, 1000, deadline-1, deadline):
            fire(pair, elapsed-256, 0)
            require(pair.factory.read(LINK + field("RadioLink.power"), "B") ==
                    (7 if elapsed >= 1000 else 1,),
                    "Supervision power boost")
            expected = 2000 if elapsed < deadline else 0
            require(pair.factory.read(LINK + field("RadioLink.supervision_timeout"), "H") ==
                    (expected,), "Supervision timeout")
        pair.call("task_wait", MESSAGE, result=True)
        require(pair.factory.read(MESSAGE, "III") == (0x400001, LINK, 3), "Timeout event")
        require(pair.factory.read(at("baseband", "power.deadline"), "I") == (0,),
                "Sleep deadline retained")
    return pair.results()
