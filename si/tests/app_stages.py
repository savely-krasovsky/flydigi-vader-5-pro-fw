"""Boundaries within the application task.

The factory image has the board and configuration helpers inlined in
app_core, so its stages start at fixed offsets. The rebuilt image calls
a function for each of them.
"""

from typing import NamedTuple

from machine import RETURN, require


class Stage(NamedTuple):
    offset: int
    function: str


ENTRY = Stage(0, "app_core")
PORTS = Stage(0x32, "gpio_start")
SLEEP_SOURCE = Stage(0xe8, "power_start")
SLEEP_TIMERS = Stage(0x2b0, "sleep_timer_start")
BOARD_POWER = Stage(0x314, "board_power_setup")
ADC_SETUP = Stage(0x372, "adc_init")
CONFIGURATION = Stage(0x5be, "user_config_load")
DEVICES = Stage(0x7a0, "devices_init")
# Frame of app_core in the factory image.
FRAME = 320


def stage(machine, boundary):
    if machine.factory:
        return machine.symbols["app_core"] + boundary.offset
    return machine.symbols[boundary.function]


def check_frame(machine, top, message):
    """The frame tells whether the factory stage left the stack balanced."""
    require(not machine.factory or machine.cpu.get_reg("sp") == top - FRAME, message)


def call_stage(machine, start, end):
    """Run one stage. The fixture supplies the live registers of an inlined one."""
    if not machine.factory:
        machine.call(start.function)
        return
    stop = stage(machine, end)
    machine.hook(stop, lambda *_: machine.cpu.set_reg("rets", RETURN))
    try:
        machine.call(stage(machine, start))
    finally:
        machine.cpu.del_breakpoint(stop)
        del machine.hooks[stop]


def isolate_app_core(cpu):
    """Run the inlined app_core_init after the board and services are ready."""
    if not cpu.factory:
        for name in ("board_init", "app_chip_set_osc_cap", "event_start",
                     "sd_start", "syscfg_tools_init"):
            cpu.hook(name, lambda *_: 0)
