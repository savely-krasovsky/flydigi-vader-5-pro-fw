"""Boundaries within the single matched 3.6.0.5 application task.

The board and configuration helpers are inlined. Use the same stage
offsets in each CPU so fixtures neither require exported test entries nor
skip the task prologue when starting at the service tables.
"""

from machine import RETURN

# Offsets into app_core.
ENTRY = 0
PORTS = 0x32
SLEEP_SOURCE = 0xe8
SLEEP_TIMERS = 0x2b0
BOARD_POWER = 0x314
ADC_SETUP = 0x372
CONFIGURATION = 0x5be
DEVICES = 0x7a0
FRAME = 320


def stage(machine, offset):
    return machine.symbols["app_core"] + offset


def call_stage(machine, start, end):
    """Run just one inlined stage with its live registers supplied by the fixture."""
    stop = stage(machine, end)
    machine.hook(stop, lambda *_: machine.cpu.set_reg("rets", RETURN))
    try:
        machine.call(stage(machine, start))
    finally:
        machine.cpu.del_breakpoint(stop)
        del machine.hooks[stop]
