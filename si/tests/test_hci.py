"""Capture the HCI commands emitted for each supported connection type."""

from board import Board, controller


def test_create(elf):
    si = Board(elf=elf)
    si.store(controller("peer_address"), bytes.fromhex("102030405060"))
    for mode, params in ((15, "18cc010033e401"), (19, "18330000000001"),
                         (18, "06330000000001"), (20, "06330000000001")):
        si.write(controller("mode"), "B", mode)
        si.write(controller("flags"), "I", 0xFFFFFFFF)
        assert si.call("bluetooth_connect") == 16
        assert si.read(controller("flags"), "I") == (0xFFEFFFFF,)
        packet = bytes.fromhex("05040d 605040302010 " + params)
        assert si.events == [("hci", 1, packet)]


def test_command_fields(elf):
    class SingleStepBoard(Board):
        def run(self, count):
            # Force every call to a ROM or transport hook onto a chunk boundary.
            return super().run(1)

    si = SingleStepBoard(elf=elf)
    si.store(0x18030, b"Adv")
    si.store(0x18010, b"1LV\0")
    si.write(0x18000, "II", 0x2008, 0x18010)
    assert si.call("hci_command", 0x18000, 3, 3, 0x18030) == 7
    assert si.events == [("hci", 1, bytes.fromhex("08200403") + b"Adv")]
