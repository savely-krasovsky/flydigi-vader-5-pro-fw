"""Boot the exported SDK's monitor application from the flat image."""

from pi32v2_emu import IDLE

from addresses import at, size
from context import Contexts, SWITCH
from machine import FLASH, RETURN, VECTORS, require
from memory import BASE, TABLE, VALID
from sd_boot import BTIF, PARAMETERS, SdBoot

TIMER0, DEBUG_KEY = 0x1E0400, 0x101044
APP_CREATE, APP_START = 0, 1


class MonitorBoard(SdBoot, Contexts):
    split_startup = False
    vm_size = 16384

    def mmio(self, address, width, write, value):
        # Plain BR23 registers, with immediate oscillator settling and debug unlock.
        if 0x100000 <= address < 0x200000:
            self.regs.setdefault(address, 0)
        if address == TIMER0 and not write and self.regs[address] & 1:
            self.regs[address] |= 0x8000
        if address == DEBUG_KEY and write:
            require(value == 0xE7, "Debug register key")
            value = self.regs[address] ^ 1
        return super().mmio(address, width, write, value)


def test_minimal(elf, binary):
    board = MonitorBoard(app=binary.read_bytes(), names=elf)
    cpu, symbols = board.cpu, board.symbols
    require(symbols["acl_tx_pool"] == symbols["acl_tx_pool_end"] ==
            symbols["acl_rx_pool"] == symbols["acl_rx_pool_end"], "Monitor reserves no ACL pools")
    require("bt_set_osc_cap" not in symbols and "RF_mdm_init" not in symbols,
            "The monitor links without the Bluetooth radio")
    monitor = symbols["monitor"]
    require(symbols["app_begin"] == monitor and
            symbols["app_end"] == monitor + size("application"), "Monitor registry")

    startup = ["app_chip_set_osc_cap", "monitor_early_init", "event_start", "sd_start", "app_main"]
    calls = []
    for name in startup:
        board.observe_call(name, lambda *_, name=name: calls.append(name))
    board.observe_call("monitor_start", lambda app, state, *_: calls.append((app, state)))

    # Let reset initialize all RAM, including the clock rates prefilled by Contexts.
    board.store(0, b"\xa5" * (symbols["__bss_start"] + symbols["__bss_size"]))
    cpu.mmu(BASE, 0x30000, TABLE, 7, VALID, VALID - 1)
    cpu.irq_setup(VECTORS, SWITCH)
    cpu.set_reg("icfg", 0x300)
    cpu.set_reg("sp", board.call_stack)
    cpu.set_reg("rets", RETURN)
    cpu.set_reg(0, PARAMETERS)
    cpu.pc = FLASH
    board.terminated = False
    board.resume(FLASH, 200000, allow_idle=True)
    require(cpu.status == IDLE, "Kernel reached idle")
    require(board.read(at("physics_mem", "begin"), "I") == (symbols["__heap_start"],),
            "Monitor uses the page pool reserved by its linker script")
    require(board.read(at("spi_flash", "state.jedec_id"), "I") == (board.jedec,), "NOR ID")
    require(board.read(at("btif_cfg"), "I") == (BTIF,), "Address volume loaded")
    require(calls == [*startup, (monitor, APP_CREATE), (monitor, APP_START)], f"Monitor startup {calls}")
    require(board.read(at("monitor", "state"), "B") == (APP_START,), "Monitor started")
    require(board.read(at("active_apps"), "I") == (at("monitor", "entry"),), "Monitor active")
    require(board.read(at("readings", "early_hz"), "I") == (96000000,), "Clock at early init")
    require(board.read(at("readings", "system_hz"), "I") == (96000000,), "Monitor system clock")
    require(board.read(at("readings", "start_status"), "i") == (0,), "Monitor start result")

    require(board.read(at("spi_flash", "state.partition.size"), "I") == (board.vm_size,),
            "Monitor VM partition")
    require(board.read(at("vm_volume", "state.banks[0].size"), "I") == (4096,),
            "Monitor limits VM to two 4 KiB banks")
    require(not any(board.call("btif_eara_check_id", key) for key in range(100, 128)),
            "Monitor reserves no BTIF slots")

    require(symbols["clock_critical_handler_end"] - symbols["clock_critical_handler_begin"] == 16,
            "Monitor retains only the timer and tick clock callbacks")

    # The monitor supplies its own power handling without the gamepad policy.
    for present in (1, 0):
        board.call("charge_input_power", present)
        require(board.read(at("readings", "input_power"), "B") == (present,), "Monitor supply")
