"""Start the controller and deliver the first Classic interrupts."""

from machine import require
from test_diff_classic_start import ControllerPort, check_layers, start_layers
from test_diff_classic_sleep import CLEAR, STATUS
from test_diff_le import radio_pair


def test_classic_start(elf, app):
    # Check the vectors and the worker callbacks against the symbols of each
    # image before driving both registered Classic IRQs.
    pair = radio_pair(elf, app, ControllerPort)
    for cpu in pair.both:
        cpu.call(cpu.symbols["mailbox_init"])
        cpu.call(cpu.symbols["controller_launch"], budget=30000)
        start_layers(cpu)
        check_layers(cpu)
        cpu.regs[STATUS] = 2
        cpu.regs[CLEAR] = 0
        cpu.interrupt(27, budget=100000)
        require(cpu.regs[CLEAR] == 2, "Classic RX acknowledgement")
        cpu.regs[STATUS] = 0
        cpu.interrupt(28)
    require(pair.factory.accesses == pair.rebuilt.accesses, "Controller startup and IRQ I/O")
