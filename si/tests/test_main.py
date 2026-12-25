"""Run Main's linked ARM client against the linked PI32v2 server."""

import sys
from pathlib import Path

from board import BOARD, BUFFER as CHUNK_BUFFER, COMPLETE, CONTROLLER, TX, Board
from machine import require

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "main/tests"))
from elf import field, sym
from test_command import BUFFER, PACKET, Firmware


def check(main, component):
    arm = Firmware(Path(main).read_bytes())
    si = Board(elf=component)
    seen = []

    def transfer(tx, length, rx, size):
        require(length == size == 32, "Main transfer widths")
        frame = bytes(arm.cpu.mem_read(tx, length))
        seen.append(frame[2])
        arm.cpu.mem_write(tx, b"\xcc" * length)
        arm.cpu.mem_write(rx, si.transfer(frame))

    def receive(rx, length, slow):
        require(length == 32 and slow in (0, 1), "Main receive arguments")
        si.call(si.report)
        arm.cpu.mem_write(rx, si.cpu.peek(TX, length))

    for name in ("display_bus_transfer", "display_bus_transfer_slow"):
        arm.stub(sym(name), transfer, 4)
    arm.stub(sym("display_bus_receive"), receive, 3)
    arm.stub(sym("device_info"), lambda: PACKET, 0)
    serial = PACKET + field("DeviceInfo.serial")
    version = PACKET + field("DeviceInfo.main_version")
    arm.cpu.mem_write(version, b"\x28\x72")
    arm.cpu.mem_write(serial, bytes(range(13)))
    require(arm.call(sym("board_version"), version, BUFFER, 130) == 1, "Main rejected SI")
    require(arm.cpu.mem_read(BUFFER, 2) == b"\x05\x36", "SI version")
    require(si.cpu.peek(CONTROLLER + 682, 13) == bytes(range(13)), "Serial")
    require(arm.call(sym("board_select"), 1, 1, serial, 13) == 1, "Select Switch")
    require(si.events == [("post", b"btmainstack", 0x400007, 0, 0)], "Connect event")
    require(arm.call(sym("board_pair"), 2) == 1 and si.events[-1] == ("reset",), "Pairing")
    arm.cpu.mem_write(PACKET, b"\x33\x02\x01\x04\x03")
    require(arm.call(sym("board_display"), PACKET) == 1, "Indicator")
    require(si.events == [("animation", 4, 0)], "Switch pairing indicator")
    output = bytes(range(24))
    arm.cpu.mem_write(PACKET, output)
    si.write(CONTROLLER + 58, "BB", 88, 55)
    si.pins[1] &= ~(1 << 11)
    for tx, slow in ((PACKET, 0), (0, 0), (0, 1)):
        require(arm.call(sym("board_exchange"), tx, BUFFER, slow) == 1, "Exchange")
        require(si.cpu.peek(CONTROLLER + 944, 24) == output, "Main sample")
        report = bytes([0x30, 16, 0, 0, 0, 0, 0, 0, 88, 55])
        require(arm.cpu.mem_read(BUFFER, 10) == report, "Board report")

    for name, offset, length in (("upload_animation", 60, 320), ("upload_colors", 76, 30)):
        si.write(BOARD + offset, "IHBBHHI", CHUNK_BUFFER, length, 0, 0, 0, 0, COMPLETE)
        data = bytes(i % 251 for i in range(length))
        arm.cpu.mem_write(PACKET, data)
        require(arm.call(sym(name), PACKET, length, limit=50000) == 1, name)
        require(si.events[0][:2] == ("complete", data), "Reassembled payload")

    require(set(seen) == {0x20, 0x22, 0x23, 0x24, 0x31, 0x32, 0x33}, "Incomplete command set")
    print(f"Main ARM to SI PI32v2: {len(seen)} requests across all seven commands and two polls")


if __name__ == "__main__":
    check(*sys.argv[1:])
