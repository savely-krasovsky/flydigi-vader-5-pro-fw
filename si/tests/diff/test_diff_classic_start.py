"""Trace the controller task from transport setup to the first mailbox wait."""

from addresses import at, field, size
from baseband import radio_value
from controller_start import prepare_controller
from machine import VECTORS, require
from storage import Storage
from test_diff_classic_clock import SLOTS, STATE
from test_diff_classic_sleep import CLIENT, COMMON, SleepPort
from test_diff_exchange import EXCHANGE, BASE
from test_diff_le import POWER, RadioPair, radio_pair
from test_diff_le_worker import WORKER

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
            value = self.at(self.reads[BASE].pop(0))
        else:
            value = self.regs[address]
        self.accesses.append((address, write, radio_value(self, address, value)))
        return value


# What the controller task sets up, in addition to the event queues and timers.
CONTROLLER_STATE = tuple((at(name), size(name)) for name in (
    "controller_workers", "hci_info", "hci_transport", "controller_pending", "hci_controller",
    "le_layer", "le_event_memory", "advertising", "le_suggested_tx_octets",
    "le_suggested_tx_time", "le_initial_tx_octets", "le_initial_tx_time", "le_info",
    "schedule_flags", "page", "page_scan", "inquiry", "inquiry_scan", "random_page",
    "classic_exchange", "baseband", "connections", "acl_rx_quotas", "acl_tx_ready",
    "acl_rx_pool", "mailboxes", "ready_lists", "delay_bank_a", "delay_bank_b",
    "pending_ready", "terminated_tasks", "suspended_tasks", "delayed_tasks", "overflow_tasks",
    "free_list", "stacks"))


def start_layers(cpu):
    cpu.store(EXCHANGE, b"\xa5"*size("ClassicExchange"))
    cpu.store(STATE, b"\xdd"*size("Baseband"))
    cpu.store(at("connections"), b"\x5a"*size("connections"))
    for activity in ("page", "page_scan", "inquiry", "inquiry_scan", "random_page"):
        cpu.write(at(activity), "I", 0xeeeeeeee)
    cpu.regs[SLOTS] = 0xff00ff
    prepare_controller(cpu, layers=True)


def check_layers(cpu):
    le_dispatch = cpu.symbols["le_process"]
    le_vectors = cpu.symbols["le_rx_irq"], cpu.symbols["le_event_irq"]
    power_ops = cpu.symbols["classic_power_ops"]
    require(cpu.read(at("send_packet"), "I") == (cpu.symbols["controller_receive"],),
            "HCI entry")
    require(cpu.read(at("hci_controller", "worker.run"), "I") ==
            (cpu.symbols["controller_process"],),
            "HCI dispatch")
    require(cpu.read(WORKER + field("Worker.run"), "I") == (le_dispatch,), "LE dispatch")
    require(cpu.read(VECTORS+27*4, "II") == (cpu.symbols["classic_rx_irq"],
                                            cpu.symbols["classic_clock_irq"]),
            "Classic interrupt vectors")
    require(cpu.read(VECTORS+38*4, "II") == le_vectors, "LE interrupt vectors")
    require(cpu.regs[BASE] == cpu.at(EXCHANGE) and cpu.regs[COMMON] & 1024, "Classic exchange enabled")
    require(cpu.regs[SLOTS] == 0 and
            not any(cpu.load(at("baseband", "timers"), size("Baseband.timers"))),
            "Cleared slot timers")
    require(cpu.read(STATE, "II") == (cpu.at(STATE), cpu.at(STATE)) and
            not any(cpu.load(at("connections"), size("connections"))),
            "No active links")
    client, = cpu.read(POWER, "I")
    require(cpu.read(client + field("PowerClient.context"), "II") == (cpu.at(CLIENT), power_ops),
            "EDR power client")
    require(cpu.read(CLIENT, "II") == (client, 0), "Initial constraint")
    require(all(cpu.regs[VOICE+i] == 5004 * 65537 for i in (12, 16, 60, 64)),
            "Synchronous DMA banks")


def start(elf, app, model=ControllerPort, *, pair_type=RadioPair):
    pair = radio_pair(elf, app, model, pair_type=pair_type)
    pair.windows += (*CONTROLLER_STATE, (at("command_memory"), 512))
    pair.tx_pool = at("acl_tx_pool"), size("acl_tx_pool")
    pair.call("mailbox_init")
    pair.call("controller_launch", budget=30000)
    for cpu in pair.both:
        start_layers(cpu)
    pair.check("HCI, Classic and LE startup")
    for cpu in pair.both:
        check_layers(cpu)
    return pair


def test_classic_start(elf, app):
    pair = start(elf, app)
    for cpu in pair.both:
        cpu.interrupt(28)
    pair.check("First Classic clock interrupt")
    # Each bank samples the live exchange base, high half before low.
    for cpu in pair.both:
        cpu.reads[BASE] = [EXCHANGE+i*4 for i in range(8)]
    pair.call("radio_voice_buffers")
    require(not pair.factory.reads[BASE], "Incomplete DMA address sampling")
    for i, offset in enumerate((64, 60, 16, 12)):
        high = 5004 - 8*i
        require(pair.factory.regs[VOICE+offset] == (high << 16 | (high-4)), "Idle DMA bank order")
    return pair.results()
