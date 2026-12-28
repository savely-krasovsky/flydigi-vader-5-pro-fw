"""Check the LTO scheduling boundary without a factory image."""

from io import BytesIO
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import MagicMock, patch

from elftools.elf.relocation import RelocationSection
from elftools.elf.sections import Section, Symbol
from pi32v2_emu.encoding import enc
from tools.lto_assembly import Function, Op, encode
from tools.lto_link import expected_size, inventory, native_link, prepare, schedule


def sample(number=7, end=30):
    return f"""
classic_rx_irq: ; @classic_rx_irq
.Lfunc_begin{number}:
.file 4 "bluetooth" "classic_rx.c"
.loc 4 12 1
.cfi_startproc
rep .Ltmp{end} r3
r4 = r7
.Ltmp{end}:
.loc 4 14 1
r7 = r4
if (r4 == 0) goto .LBB{number}_6
.LBB{number}_6:
.GJTIS{number}_0_0_:
.short (.LBB{number}_6-.GJTIS{number}_0_0_)/2
rti
.Lfunc_end{number}:
.cfi_endproc
"""


class LTOLinkTests(unittest.TestCase):
    def test_signature_checks_code_and_table_but_allows_debug_renumbering(self):
        def signature(raw):
            return Function(raw, "classic_rx_irq").fingerprint()

        source = sample()
        self.assertEqual(signature(source), signature(sample(43, 100).replace("14 1", "53 2")))
        self.assertNotEqual(signature(source), signature(source.replace("r4 = r7", "r4 = r8")))
        self.assertNotEqual(signature(source), signature(source.replace(")/2", ")/4")))
        shifted = source.replace(".Ltmp30:\n", "").replace("r7 = r4", "r7 = r4\n.Ltmp30:")
        self.assertNotEqual(signature(source), signature(shifted))
        self.assertEqual(schedule(source), (source, {}))

    def test_trap_targets_are_local_to_the_function(self):
        def signature(first, second, jump):
            traps = (f".Ltrap_loop_start{first}:\ngoto .Ltrap_loop_start{jump}\n"
                     f".Ltrap_loop_start{second}:\ngoto .Ltrap_loop_start{second}")
            return Function(sample().replace("rti", traps), "classic_rx_irq").fingerprint()

        self.assertEqual(signature(4, 5, 4), signature(75, 76, 75))
        self.assertNotEqual(signature(4, 5, 4), signature(4, 5, 5))

    def test_only_the_known_receive_loop_may_grow(self):
        section = ".text.radio_drain_rx"
        plan = {section: "radio_drain_rx"}
        self.assertEqual(expected_size(section, 1450, plan, True), 1454)
        self.assertEqual(expected_size(section, 1450, plan, False), 1450)
        self.assertEqual(expected_size(section, 1450, {}, True), 1450)
        self.assertEqual(expected_size(section, 1448, plan, True), 1448)
        self.assertEqual(expected_size(".text.other", 1450, plan, True), 1450)

    @patch("tools.lto_link.ELFFile")
    def test_inventory_restricts_changes_to_the_scheduled_body(self, reader):
        elf = reader.return_value
        plan = {".text.handler": "handler"}

        def snapshot(*, body=b"abcd", other=b"efgh", start=0, calls=(0, 2),
                     target="send", owner=1, addend=0):
            elf.stream = BytesIO(body + other)
            text = dict(sh_type="SHT_PROGBITS", sh_flags=6, sh_addralign=2, sh_size=4)
            sections = [Section(dict(text, sh_offset=0), ".text.handler", elf),
                        Section(dict(text, sh_offset=4), ".text.helper", elf)]
            rel = MagicMock(spec=RelocationSection)
            rel.__getitem__.side_effect = {"sh_flags": 0, "sh_info": owner}.__getitem__
            rel.iter_relocations.return_value = [
                dict(r_offset=i, r_info_sym=1, r_info_type=1, r_addend=addend) for i in calls
            ]
            elf.iter_sections.return_value = [dict(sh_flags=0), *sections, rel]
            info = dict(bind="STB_GLOBAL", type="STT_FUNC")
            elf.get_section_by_name.return_value.iter_symbols.return_value = [
                Symbol(dict(st_shndx=1, st_value=start, st_size=4, st_info=info), "handler"),
                Symbol(dict(st_shndx="SHN_UNDEF"), target),
            ]
            return inventory(MagicMock(), plan)

        original = snapshot()
        self.assertEqual(snapshot(calls=(0,)), snapshot(body=b"cdab", calls=(2,)))
        self.assertNotEqual(original, snapshot(calls=(0,)))
        self.assertNotEqual(original, snapshot(target="drop"))
        self.assertNotEqual(original, snapshot(addend=2))
        self.assertNotEqual(original, snapshot(start=2))
        self.assertNotEqual(original, snapshot(other=b"ghef"))
        self.assertNotEqual(snapshot(owner=2, calls=(0,)), snapshot(owner=2, calls=(2,)))

    def test_locations_follow_operations(self):
        f = Function(sample(), "classic_rx_irq")
        other = f.blocks[0]
        left, right = other[2:4]
        other[2:4] = right, left
        rendered = "\n".join(f.render())
        self.assertIn(".loc 4 14 1\nr7 = r4", rendered)
        self.assertIn(".loc 4 12 1\nr4 = r7", rendered)
        self.assertIn(".GJTIS7_0_0_:", rendered)
        self.assertEqual(rendered.count(".Ltmp30:"), 1)

    def test_register_exchange_is_simultaneous(self):
        op = Op("r1 = [r10+r11<<2]")
        op.registers({1: 10, 10: 1})
        self.assertEqual(op.text, "r10 = [r1+r11<<2]")
        with self.assertRaises(ValueError):
            op.replace("r7", "r4")

    def test_order_only_for_known_loop(self):
        body = """define void @le_set_adv_channels() {
  %39 = add nuw nsw i32 %10, 37
  %40 = trunc i32 %39 to i8
  call void @llvm.dbg.value(metadata i32 %39, i64 0, metadata !8, metadata !4)
  store i32 %39, i32* %p
  ret void
}
"""
        order = "  uselistorder i32 %39, { 1, 0 }"
        self.assertEqual(prepare(body), body.replace("\n}", "\n" + order + "\n}"))
        edit = body.replace("i32 %39, i32* %p", "i32 0, i32* %p")
        self.assertEqual(prepare(edit), edit)

    def test_only_planned_functions_drop_variable_locations(self):
        body = """define void @classic_rx_irq() {
  call void @llvm.dbg.value(metadata i8 %4, i64 0, metadata !8, metadata !4), !dbg !1
  store i8 %4, i8* %p, !dbg !1
  ret void
}
"""
        helper = body.replace("classic_rx_irq", "helper")
        expected = body.replace("metadata i8 %4", "metadata i32 undef")
        self.assertEqual(prepare(body + helper), expected + helper)

    def test_symbolic_r3_operands(self):
        def words(line):
            values = line.split(";")[0].strip().removeprefix(".short ")
            return b"".join(pack("<H", int(value, 0)) for value in values.split(", "))

        source = """[sp] = r10
ifs (r2 > -2) {
.loc 3 4 2
r5 = 0
r6 = 0
} else {
r6 = 1
}
r10 += r3  #
[r4+8] += -1
"""
        lines = encode(source).splitlines()
        self.assertEqual(words(lines[0]), enc("st.w.sp.l", r=10, n=0))
        self.assertEqual(words(lines[1]), enc("ifs.gt.ri.s12", r=2, n=4094, t=1, e=1))
        self.assertEqual(words(lines[-2]), enc("add.rr.p", d=10, s=3))
        self.assertEqual(words(lines[-1]), enc("rmw.add.s12", r=4, n=2, m=4095))
        with self.assertRaises(ValueError):
            encode("if (r2 == 0) {\nr5 = 1\n")
        with self.assertRaises(ValueError):
            encode("[r4+1] += 2\n")

    def test_repeat_keeps_its_debug_label(self):
        source = "rep .Ltmp6 r4\nr2 = r3\ndummy\n.Ltmp6:\n"
        self.assertEqual(encode(source), "rep r4 {\nr2 = r3\n}\n.Ltmp6:\n")
        with self.assertRaises(ValueError):
            encode("rep .Ltmp7 r4\nr2 = r3\n")

    def test_preserve_object_and_archive_order(self):
        with TemporaryDirectory() as work:
            path = Path(work)
            plain = path / "native.o"
            bitcode = path / "first.o"
            second = path / "second.o"
            plain.write_bytes(b"\x7fELF")
            bitcode.write_bytes(b"BC\xc0\xde")
            second.write_bytes(bitcode.read_bytes())
            args = ["bin/lto-wrapper", "--plugin-opt=mcpu=r3", "-Lout", str(plain),
                    str(bitcode), "lib.a", str(second), "-o", "layout.elf"]
            obj = path / "layout.elf.lto.o"
            self.assertEqual(native_link(args, obj),
                             [Path("bin/ld"), "-Lout", str(plain), obj, "lib.a", "-o", "layout.elf"])


if __name__ == "__main__":
    unittest.main()
