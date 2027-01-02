"""Independent expectations for endpoint selection and power restoration."""

from addresses import field
from board import controller
from usb import CONTROL, DEVICE, INDEX, IO, WORK, Usb

BUFFER = DEVICE + field("UsbDevice.buffer")
REMAINING = DEVICE + field("UsbDevice.remaining")
SEND_ZERO = DEVICE + field("UsbDevice.send_zero")
STATE = DEVICE + field("UsbDevice.state")


def test_access(elf):
    si = Usb(elf=elf)
    si.usb[(2, 20)] = 0x57
    si.usb[(2, 21)] = 0x13
    si.usb[(2, 22)] = 1
    # The SDK inlines its RXCSR read. Discard a byte and check both status
    # bytes after the FIFO flush, including the unrelated bits left alone.
    assert si.call("usb_g_ep_read", 0, 2, 0, 1, 0) == 1
    assert (si.usb[(2, 20)], si.usb[(2, 21)]) == (0x13, 0x12)
    si.call("usb_ep0_Set_Stall", 0)
    assert si.usb[INDEX] == 0
    assert si.usb[(0, 17)] == 0x60
    si.regs[CONTROL] = 1
    assert si.call("usb_g_ep_read", 0, 2, 0, 1, 0) == 0
    assert si.usb[INDEX] == 0


def test_endpoint_interrupt_masks(elf):
    si = Usb(elf=elf)
    for direction, reg in (("tx", 7), ("rx", 9)):
        si.usb[reg], si.usb[reg + 1] = 3, 0xA0
        si.call(f"usb_set_intr_{direction}e", 0, 8)
        assert (si.usb[reg], si.usb[reg + 1]) == (3, 0xA1)
        si.call(f"usb_clr_intr_{direction}e", 0, 1)
        assert (si.usb[reg], si.usb[reg + 1]) == (1, 0xA1)
        si.call(f"usb_clr_intr_{direction}e", 0, -1)
        assert (si.usb[reg], si.usb[reg + 1]) == (0, 0)


def test_reply_length(elf):
    si = Usb(elf=elf)
    si.write(BUFFER, "I", WORK)
    si.store(WORK + 128, b"reply")
    for requested, count, short in ((0, 0, 0), (3, 3, 0), (5, 5, 0), (9, 5, 1), (65537, 1, 0)):
        si.store(WORK, b"......")
        assert si.call("usb_stage", DEVICE, requested, WORK + 128, 5) == WORK
        assert si.read(REMAINING, "HII") == (count, WORK, WORK)
        assert si.read(SEND_ZERO, "B") == (short,)
        assert si.load(WORK, 6) == b"reply"[:count].ljust(6, b".")


def test_hid_setup_buffer(elf):
    si = Usb(elf=elf)
    si.write(controller("mode"), "B", 10)
    si.write(BUFFER, "I", WORK)
    for handler in ("hid_setup", "hid_aux_setup"):
        for request in (WORK + field("UsbWorkspace.request"), WORK):
            # Copying seven bytes overwrites wIndex in the shared buffer.
            si.write(request, "BBHHH", 0x81, 6, 0x2100, 3, 7)
            si.call(handler, DEVICE, request)
            assert si.read(WORK + 7, "H") == (0 if request == WORK else 120,)

            # The vibration template clears the low byte of wLength.
            si.write(request, "BBHHH", 0xc1, 1, 0, 0, 7)
            si.call(handler, DEVICE, request)
            assert si.load(WORK, 7) == bytes([0, 8, 0, 255, 255, 0, 0])
            assert si.read(REMAINING, "H") == (0 if request == WORK else 7,)
            assert si.read(SEND_ZERO, "B") == (0,)


def test_power(elf):
    si = Usb(elf=elf)
    si.write(DEVICE, "B", 57)
    si.call("usb_bus_reset", DEVICE)
    assert si.read(STATE, "B") == (2,)
    # Disable EP1..EP4 in order without interrupting the control endpoint.
    writes = [value for reg, _, write, value in si.io if write and reg == CONTROL]
    assert writes == [0x100005, 0x300005, 0x700005, 0xF00005]
    assert si.regs[CONTROL] == 0xF00005
    assert si.usb[0] == 0
    si.call("usb_suspend")
    assert si.regs[IO] == 0x944
    assert not si.regs[CONTROL] & 1
    si.call("usb_resume")
    assert si.regs[IO] == 0x44
    assert si.regs[CONTROL] & 1
    assert si.usb[0] == 57
    assert si.read(STATE, "B") == (3,)
