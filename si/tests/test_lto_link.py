"""Check the LTO scheduling boundary without a factory image."""

from io import BytesIO
from pathlib import Path
from struct import pack
from unittest.mock import MagicMock

import pytest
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


def test_signature_checks_code_and_table_but_allows_debug_renumbering():
    def signature(raw):
        return Function(raw, "classic_rx_irq").fingerprint()

    source = sample()
    assert signature(source) == signature(sample(43, 100).replace("14 1", "53 2"))
    assert signature(source) != signature(source.replace("r4 = r7", "r4 = r8"))
    assert signature(source) != signature(source.replace(")/2", ")/4"))
    shifted = source.replace(".Ltmp30:\n", "").replace("r7 = r4", "r7 = r4\n.Ltmp30:")
    assert signature(source) != signature(shifted)
    assert schedule(source) == (source, {})


def test_trap_targets_are_local_to_the_function():
    def signature(first, second, jump):
        traps = (f".Ltrap_loop_start{first}:\ngoto .Ltrap_loop_start{jump}\n"
                 f".Ltrap_loop_start{second}:\ngoto .Ltrap_loop_start{second}")
        return Function(sample().replace("rti", traps), "classic_rx_irq").fingerprint()

    assert signature(4, 5, 4) == signature(75, 76, 75)
    assert signature(4, 5, 4) != signature(4, 5, 5)


def test_only_the_known_receive_loop_may_grow():
    section = ".text.radio_drain_rx"
    plan = {section: "radio_drain_rx"}
    assert expected_size(section, 1450, plan, True) == 1454
    assert expected_size(section, 1450, plan, False) == 1450
    assert expected_size(section, 1450, {}, True) == 1450
    assert expected_size(section, 1448, plan, True) == 1448
    assert expected_size(".text.other", 1450, plan, True) == 1450


def test_inventory_restricts_changes_to_the_scheduled_body(monkeypatch):
    elf = MagicMock()
    monkeypatch.setattr("tools.lto_link.ELFFile", lambda stream: elf)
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
    assert snapshot(calls=(0,)) == snapshot(body=b"cdab", calls=(2,))
    assert original != snapshot(calls=(0,))
    assert original != snapshot(target="drop")
    assert original != snapshot(addend=2)
    assert original != snapshot(start=2)
    assert original != snapshot(other=b"ghef")
    assert snapshot(owner=2, calls=(0,)) != snapshot(owner=2, calls=(2,))


def test_locations_follow_operations():
    f = Function(sample(), "classic_rx_irq")
    other = f.blocks[0]
    left, right = other[2:4]
    other[2:4] = right, left
    rendered = "\n".join(f.render())
    assert ".loc 4 14 1\nr7 = r4" in rendered
    assert ".loc 4 12 1\nr4 = r7" in rendered
    assert ".GJTIS7_0_0_:" in rendered
    assert rendered.count(".Ltmp30:") == 1


def test_register_exchange_is_simultaneous():
    op = Op("r1 = [r10+r11<<2]")
    op.registers({1: 10, 10: 1})
    assert op.text == "r10 = [r1+r11<<2]"
    with pytest.raises(ValueError):
        op.replace("r7", "r4")


def test_order_only_for_known_loop():
    body = """define void @le_set_adv_channels() {
  %39 = add nuw nsw i32 %10, 37
  %40 = trunc i32 %39 to i8
  call void @llvm.dbg.value(metadata i32 %39, i64 0, metadata !8, metadata !4)
  store i32 %39, i32* %p
  ret void
}
"""
    order = "  uselistorder i32 %39, { 1, 0 }"
    assert prepare(body) == body.replace("\n}", "\n" + order + "\n}")
    edit = body.replace("i32 %39, i32* %p", "i32 0, i32* %p")
    assert prepare(edit) == edit


def test_only_planned_functions_drop_variable_locations():
    body = """define void @classic_rx_irq() {
  call void @llvm.dbg.value(metadata i8 %4, i64 0, metadata !8, metadata !4), !dbg !1
  store i8 %4, i8* %p, !dbg !1
  ret void
}
"""
    helper = body.replace("classic_rx_irq", "helper")
    expected = body.replace("metadata i8 %4", "metadata i32 undef")
    assert prepare(body + helper) == expected + helper


def test_symbolic_r3_operands():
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
    assert words(lines[0]) == enc("st.w.sp.l", r=10, n=0)
    assert words(lines[1]) == enc("ifs.gt.ri.s12", r=2, n=4094, t=1, e=1)
    assert words(lines[-2]) == enc("add.rr.p", d=10, s=3)
    assert words(lines[-1]) == enc("rmw.add.s12", r=4, n=2, m=4095)
    with pytest.raises(ValueError):
        encode("if (r2 == 0) {\nr5 = 1\n")
    with pytest.raises(ValueError):
        encode("[r4+1] += 2\n")


def test_repeat_keeps_its_debug_label():
    source = "rep .Ltmp6 r4\nr2 = r3\ndummy\n.Ltmp6:\n"
    assert encode(source) == "rep r4 {\nr2 = r3\n}\n.Ltmp6:\n"
    with pytest.raises(ValueError):
        encode("rep .Ltmp7 r4\nr2 = r3\n")


def test_preserve_object_and_archive_order(tmp_path):
    plain = tmp_path / "native.o"
    bitcode = tmp_path / "first.o"
    second = tmp_path / "second.o"
    plain.write_bytes(b"\x7fELF")
    bitcode.write_bytes(b"BC\xc0\xde")
    second.write_bytes(bitcode.read_bytes())
    args = ["bin/lto-wrapper", "--plugin-opt=mcpu=r3", "-Lout", str(plain),
            str(bitcode), "lib.a", str(second), "-o", "layout.elf"]
    obj = tmp_path / "layout.elf.lto.o"
    assert native_link(args, obj) == [Path("bin/ld"), "-Lout", str(plain), obj, "lib.a",
                                      "-o", "layout.elf"]
