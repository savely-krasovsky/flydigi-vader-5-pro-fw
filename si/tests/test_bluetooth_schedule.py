"""Exercise the Bluetooth task scheduler independently of the factory image."""

from struct import pack
import unittest

from pi32v2_emu.encoding import enc
from tools.bluetooth_schedule import allocate, bluetooth_assembly, chains
from tools.relocations import usb_leaf
from tools.task_assembly import Line, encode, fingerprint, parse


class BluetoothScheduleTests(unittest.TestCase):
    def test_code_and_data_must_both_match(self):
        task = ["bluetooth_task:", "call task_delay", ".cfi_endproc"]
        data = [".section .rodata.label", "label:", ".byte 3"]
        lines = parse(task + data, include_data=True)
        self.assertEqual([line.text for line in lines], task + data)
        self.assertNotEqual(fingerprint(lines), fingerprint(parse(task)))
        self.assertIsNone(bluetooth_assembly(task + data))
        self.assertFalse(parse(task + data + [".section .debug_line", ".globl helper"],
                               include_data=True))

    def test_move_fall_through_and_invert(self):
        incoming = ["start:", "if (r1 != 0) goto active", "idle:", "r2 = 0", "goto end",
                    "active:", "r2 = 1", "end:", "call report"]
        lines = chains(list(map(Line, incoming)), ["start", "active", "idle", "end"])
        self.assertEqual([line.text for line in lines], [
            "start:", "if (r1 == 0) goto idle", "active:", "r2 = 1", "goto end",
            "idle:", "r2 = 0", "end:", "call report",
        ])
        incoming[1] = "if (r1 != 0) goto end"
        with self.assertRaises(ValueError):
            chains(list(map(Line, incoming)), ["start", "active", "idle", "end"])

    def test_only_the_detach_pointer_crosses_the_call_in_r2(self):
        block = ["r6 = 0", "r6 = r8 + 224", "b[r6+0] = r11", "call board_disconnect_usb",
                 "[r6+104] |= 0x10000000", "r6 = r12"]
        for ipra, base in ((True, "r2"), (False, "r6")):
            lines = list(map(Line, block))
            allocate(lines, ipra)
            self.assertEqual([line.text for line in lines], [
                "r6 = 0", f"{base} = r8 + 224", f"b[{base}+0] = r10", "call board_disconnect_usb",
                f"[{base}+104] |= 0x10000000", "r6 = r15",
            ])

    def test_usb_leaf_register_contract(self):
        load = enc("li.u32", r=1, n=0x3000)
        store = enc("st.w", d=0, b=1, n=1)
        ret = enc("rts")
        body = load + store
        self.assertTrue(usb_leaf(body + ret))
        for bad in [enc("li.u8", r=2, n=0), enc("li.u32", r=8, n=4),
                    enc("add.modimm.rri.p", d=2, s=0, n=1), enc("call.l", n=0), ret]:
            self.assertFalse(usb_leaf(body + bad + ret))
        self.assertFalse(usb_leaf(body))
        self.assertFalse(usb_leaf(body[1:] + ret))

    def test_two_arms_and_word_offset(self):
        block = ["if (r1 != 8) {", "r0 = 4", "r2 = 1", "} else {", "r0 = 2", "}",
                 "[r7+88] += 1"]
        lines = list(encode(list(map(Line, block))))

        def words(directive):
            data = directive.split(";")[0].strip().removeprefix(".short ")
            return b"".join(pack("<H", int(word, 0)) for word in data.split(", "))

        self.assertEqual(len(lines), 5)
        self.assertEqual(words(lines[0]), enc("if.ne.ri.s12", r=1, n=8, t=1, e=1))
        self.assertEqual(words(lines[-1]), enc("rmw.add.s12", r=7, n=22, m=1))
        with self.assertRaises(ValueError):
            list(encode([Line("[r3+2] += 1")]))
