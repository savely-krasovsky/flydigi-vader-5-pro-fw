"""Enter inlined startup stages with the registers computed by each image."""

from functools import lru_cache

from machine import RETURN, Machine, require

# Frame of dongle_transition in the factory image.
FRAME = 188
SERVICES = (
    "clock_set", "radio_set_clock", "p33_or_1byte", "board_io_start", "gamepad_sample",
    "switch_load_calibration", "syscfg_read", "channels_reset", "os_time_dly",
    "register_sys_event_handler", "controller_launch", "controller_wait_ready", "mapping_validate",
)


class Transition(Machine):
    def mmio(self, address, width, write, value):
        # USB pins are initialized before the first gamepad scan.
        if width == 4 and address in (0x1E5100, 0x1E1800):
            return 0
        return super().mmio(address, width, write, value)


def call_target(cpu, name):
    # The CPU fetches code in RAM through its instruction alias.
    address = cpu.symbols[name]
    return address + 0x2000000 if address < 0x200000 else address


@lru_cache(maxsize=12)
def checkpoint(name, *, elf=None, app=None):
    """Run the prefix once on a separate CPU, stopping before the named call.
    Return the resume address, the registers and the stack in use."""
    cpu = Transition(elf=elf, app=app)
    for symbol in SERVICES:
        cpu.hook(symbol, lambda *_: 0)
    stop = call_target(cpu, name)
    intent = 0x18D00
    cpu.write(intent, "4I", 0, 1, 0, 0)
    c = cpu.cpu
    c.set_reg("sp", cpu.call_stack)
    c.set_reg("rets", RETURN)
    c.set_reg(1, 1)
    c.set_reg(2, intent)
    c.pc = cpu.symbols["dongle_transition"]
    cpu.terminated = False
    cpu.resume(c.pc, 30000, (stop,))
    require(c.pc == stop, f"Transition did not reach {name}")
    sp = c.get_reg("sp")
    require(not cpu.factory or cpu.call_stack - sp == FRAME, "Dongle transition frame")
    return c.get_reg("rets"), tuple(c.r), cpu.load(sp, cpu.call_stack - sp)


def run_stage(cpu, image, after, before, *, result=0):
    """Use the fixture's own memory and peripherals between two calls."""
    pc, registers, stack = checkpoint(after, **image)
    c = cpu.cpu
    for i, value in enumerate(registers):
        c.set_reg(i, value)
    c.set_reg(0, result)
    c.set_reg("sp", cpu.call_stack - len(stack))
    if not cpu.factory:
        cpu.store(cpu.call_stack - len(stack), stack)
    c.set_reg("rets", pc)
    c.pc = pc
    stop = call_target(cpu, before)
    if stop not in cpu.hooks:
        c.add_breakpoint(stop)
    cpu.events.clear()
    cpu.terminated = False
    cpu.resume(pc, 30000, (stop,))
    if stop not in cpu.hooks:
        c.del_breakpoint(stop)
    require(c.pc == stop and (not cpu.factory or c.get_reg("sp") == cpu.call_stack - FRAME),
            f"Startup between {after} and {before}")
