"""Trace the controller task from transport setup to the first mailbox wait."""

from diff_classic_clock import SLOTS, STATE
from diff_classic_sleep import CLEAR, CLIENT, COMMON, OPS, STATUS, SleepPort
from diff_exchange import EXCHANGE, BASE
from diff_le import LAYER, POWER, RadioPair, radio_pair
from diff_le_worker import GROUP, WORKER
from controller_start import prepare_controller
from machine import VECTORS, require
from storage import Storage

VOICE = 0x1C0120
STARTUP = (0x1C0028, 0x1C002C, 0x1C0058, 0x1C005C, 0x1C007C, 0x1C0080, 0x1C0084, 0x1C00F0, 0x1C00F4,
           0x1CFC48, 0x1CFC50, *range(VOICE, VOICE+96, 4),
           *range(0x1C0090, 0x1C00B4, 4), 0x1CFC18)


class ControllerPort(SleepPort, Storage):
    def __init__(self, **options):
        super().__init__(seed=False, **options)
        self.regs.update(dict.fromkeys(STARTUP, 0xFFFFFFFF))
        self.regs[BASE] = 0

    def mmio(self, address, width, write, value):
        if address not in STARTUP and address != BASE:
            return super().mmio(address, width, write, value)
        require(width == 4, "Controller initialization register width")
        if write:
            self.regs[address] = value
        elif address == BASE and self.reads.get(BASE):
            value = self.reads[BASE].pop(0)
        else:
            value = self.regs[address]
        self.accesses.append((address, write, value))
        return value


def start_layers(cpu):
    cpu.store(EXCHANGE, b"\xa5"*5128)
    cpu.store(STATE, b"\xdd"*104)
    cpu.store(0x11394, b"\x5a"*288)
    cpu.store(0x4F5C, b"\xee"*20)
    cpu.regs[SLOTS] = 0xff00ff
    prepare_controller(cpu, layers=True)


def check_layers(cpu, *, relocated=False):
    if relocated:
        le_dispatch = cpu.symbols["le_process"]
        le_vectors = cpu.symbols["le_rx_irq"], cpu.symbols["le_event_irq"]
        power_ops = cpu.symbols["classic_power_ops"]
    else:
        le_dispatch = 0x1E1B290
        le_vectors = 0x1E1927A, 0x1E18916
        power_ops = OPS
    require(cpu.read(0xE578, "I") == (cpu.symbols.get("controller_receive", 0x1E181D8),),
            "HCI entry")
    require(cpu.read(0xE5A4, "I") == (cpu.symbols.get("controller_process", 0x1E182A2),),
            "HCI dispatch")
    require(cpu.read(WORKER+16, "I") == (le_dispatch,), "LE dispatch")
    require(cpu.read(VECTORS+27*4, "II") == (cpu.symbols.get("classic_rx_irq", 0x1E2432A),
                                            cpu.symbols.get("classic_clock_irq", 0x1E26480)),
            "Classic interrupt vectors")
    require(cpu.read(VECTORS+38*4, "II") == le_vectors, "LE interrupt vectors")
    require(cpu.regs[BASE] == EXCHANGE and cpu.regs[COMMON] & 1024, "Classic exchange enabled")
    require(cpu.regs[SLOTS] == 0 and not any(cpu.load(STATE+16, 64)), "Cleared slot timers")
    require(cpu.read(STATE, "II") == (STATE, STATE) and not any(cpu.load(0x11394, 288)),
            "No active links")
    client, = cpu.read(POWER, "I")
    require(cpu.read(client+8, "II") == (CLIENT, power_ops), "EDR power client")
    require(cpu.read(CLIENT, "II") == (client, 0), "Initial constraint")
    require(all(cpu.regs[VOICE+i] == 5004 * 65537 for i in (12, 16, 60, 64)),
            "Synchronous DMA banks")


def start(elf, app, model=ControllerPort, *, pair_type=RadioPair):
    pair = radio_pair(elf, app, model, pair_type=pair_type)
    pair.windows += ((GROUP, 184), (LAYER, 556), (0x4DF8, 180), (0x4F58, 24),
                     (0xE570, 8), (0xE57C, 40), (0xE5A8, 516), (0x11694, 0x1E8),
                     (EXCHANGE, 5128), (STATE, 104), (0x11394, 288),
                     (0x114C4, 88), (0xA95C, 15360))
    pair.call("mailbox_init", 0x279C)
    pair.call("controller_launch", 0x1E17E2A, budget=30000)
    for cpu in pair.both:
        start_layers(cpu)
    pair.check("HCI, Classic and LE startup")
    for cpu in pair.both:
        check_layers(cpu, relocated=pair.relocated and cpu is pair.rebuilt)
    return pair


def compare(elf, app):
    pair = start(elf, app)
    for cpu in pair.both:
        cpu.interrupt(28)
    pair.check("First Classic clock interrupt")
    # Each bank samples the live exchange base, high half before low.
    for cpu in pair.both:
        cpu.reads[BASE] = [EXCHANGE+i*4 for i in range(8)]
    pair.call("radio_voice_buffers", 0x1E23012)
    require(not pair.factory.reads[BASE], "Incomplete DMA address sampling")
    for i, offset in enumerate((64, 60, 16, 12)):
        high = 5004 - 8*i
        require(pair.factory.regs[VOICE+offset] == (high << 16 | (high-4)), "Idle DMA bank order")
    return pair.results()


def compare_application(elf, app):
    # In application.elf the vectors and worker callbacks move. Check each
    # against its own symbols before driving both registered Classic IRQs.
    pair = radio_pair(elf, app, ControllerPort)
    for cpu in pair.both:
        cpu.call(cpu.symbols.get("mailbox_init", 0x279C))
        cpu.call(cpu.symbols.get("controller_launch", 0x1E17E2A), budget=30000)
        start_layers(cpu)
        check_layers(cpu, relocated=bool(cpu.symbols))
        cpu.regs[STATUS] = 2
        cpu.regs[CLEAR] = 0
        cpu.interrupt(27, budget=100000)
        require(cpu.regs[CLEAR] == 2, "Classic RX acknowledgement")
        cpu.regs[STATUS] = 0
        cpu.interrupt(28)
    require(pair.factory.accesses == pair.rebuilt.accesses, "Controller startup and IRQ I/O")
    return len(pair.factory.accesses)


if __name__ == "__main__":
    import sys
    from machine import reference

    count = compare_application(sys.argv[1], reference(sys.argv[2]))
    print(f"Controller startup, Classic RX and clock IRQs matched {count} I/O accesses")
