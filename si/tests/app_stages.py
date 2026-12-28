"""Boundaries within the single matched 3.6.0.5 application task.

The board and configuration helpers are inlined. Use the same stage
offsets in each CPU so fixtures neither require exported test entries nor
skip the task prologue when starting at the service tables.
"""

from machine import RETURN

ENTRY = 0x1E2BFA4
PORTS = 0x1E2BFD6
SLEEP_SOURCE = 0x1E2C08C
SLEEP_TIMERS = 0x1E2C254
BOARD_POWER = 0x1E2C2B8
ADC_SETUP = 0x1E2C316
CONFIGURATION = 0x1E2C562
DEVICES = 0x1E2C744
FRAME = 320


def stage(machine, address):
    return machine.symbols.get("app_core", ENTRY) + address - ENTRY


def call_stage(machine, start, end):
    """Run just one inlined stage with its live registers supplied by the fixture."""
    stop = stage(machine, end)
    machine.hook(stop, lambda *_: machine.cpu.set_reg("rets", RETURN))
    try:
        machine.call(stage(machine, start))
    finally:
        machine.cpu.del_breakpoint(stop)
        del machine.hooks[stop]
