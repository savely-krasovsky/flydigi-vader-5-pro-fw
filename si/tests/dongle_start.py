"""Enter inlined startup stages with the registers computed by each image."""

from functools import lru_cache

from machine import Machine, RETURN, require

SERVICES = {
    "clock_set": 0x1E2F008, "radio_set_clock": 0x1E168E2,
    "p33_or": 0x9C, "board_io_start": 0x1E02E20,
    "gamepad_sample": 0x1E02E74, "switch_load_calibration": 0x1E02FE6,
    "records_read": 0x1E29A7E, "channels_reset": 0x1E0310A,
    "task_delay": 0x1908, "event_register": 0x1E2A152,
    "controller_launch": 0x1E17E2A, "controller_wait_ready": 0x1E17E48,
    "mapping_validate": 0x1E031B2,
}
FRAME = 188


class Transition(Machine):
    def mmio(self, address, width, write, value):
        # USB pins are initialized before the first gamepad scan.
        if width == 4 and address in (0x1E5100, 0x1E1800):
            return 0
        return super().mmio(address, width, write, value)


@lru_cache(maxsize=12)
def checkpoint(name, *, elf=None, app=None):
    """Run the prefix once on a separate CPU, stopping before the named call."""
    cpu = Transition(elf=elf, app=app)
    for symbol, address in SERVICES.items():
        cpu.hook(cpu.symbols.get(symbol, address), lambda *_: 0)
    stop = cpu.symbols.get(name, SERVICES[name])
    intent = 0x18D00
    cpu.write(intent, "4I", 0, 1, 0, 0)
    c = cpu.cpu
    c.set_reg("sp", cpu.call_stack)
    c.set_reg("rets", RETURN)
    c.set_reg(1, 1)
    c.set_reg(2, intent)
    c.pc = cpu.symbols.get("dongle_transition", 0x1E034D2)
    cpu.terminated = False
    cpu.resume(c.pc, 30000, (stop,))
    require(c.pc == stop, f"Transition did not reach {name}")
    require(cpu.call_stack - c.get_reg("sp") == FRAME, "Dongle transition frame")
    return c.get_reg("rets"), tuple(c.r)


def run_stage(cpu, image, after, before, *, result=0):
    """Use the fixture's own memory and peripherals between two calls."""
    pc, registers = checkpoint(after, **image)
    c = cpu.cpu
    for i, value in enumerate(registers):
        c.set_reg(i, value)
    c.set_reg(0, result)
    c.set_reg("sp", cpu.call_stack - FRAME)
    c.set_reg("rets", pc)
    c.pc = pc
    stop = cpu.symbols.get(before, SERVICES[before])
    if stop < 0x200000:
        stop += 0x2000000
    if stop not in cpu.hooks:
        c.add_breakpoint(stop)
    cpu.events.clear()
    cpu.terminated = False
    cpu.resume(pc, 30000, (stop,))
    if stop not in cpu.hooks:
        c.del_breakpoint(stop)
    require(c.pc == stop and c.get_reg("sp") == cpu.call_stack - FRAME,
            f"Startup between {after} and {before}")
