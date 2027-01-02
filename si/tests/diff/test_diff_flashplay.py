"""Compare what a Flashplay report that the link drops costs the heap."""

from addresses import at
from board import CONTROLLER, CONTROLLER_SIZE, controller
from machine import require
from memory import Stacks
from test_diff_kernel import KernelPair

DELAY = at("touch_delay")


def test_heap(elf, app):
    windows = ((at("heap_end"), 4), (at("heap_minimum"), 4), (at("heap_available"), 4),
               (at("free_list"), 8), (CONTROLLER, CONTROLLER_SIZE))
    pair = KernelPair(elf, app, windows, Stacks)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.write(controller("interrupt_state"), "B", 1)
        cpu.write(controller("le_subscribed"), "B", 0)
    # Prime the real allocator before measuring the cost of a dropped report.
    address = pair.call("malloc", 16, result=True)
    pair.call("free", address)
    initial, = pair.factory.read(at("heap_available"), "I")
    for i in range(7):
        pair.call("flashplay_send_direct", budget=10000)
        available, = pair.factory.read(at("heap_available"), "I")
        count = min(i+1, 5)
        require(initial-available == 520*count, "Retained 512-byte buffer with allocator overhead")
        require(pair.factory.read(controller("le_outstanding"), "B") == (count,), "LE flow limit")
    return pair.results()
