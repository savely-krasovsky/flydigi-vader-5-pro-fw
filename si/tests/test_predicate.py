"""Check PI32v2 register-block predication independently of the reference image."""

from struct import pack

import pytest
from elftools.elf.elffile import ELFFile
from pi32v2_emu.encoding import enc

from tools.predicate import assemble_line, assemble_step, predicate
from tools.relocations import verify_step

BRANCH = "if (r13 != -24) goto .LBB2_9\n"
TARGET = ".LBB2_9:\n"
SHIFT = "r2 = r11 << 3\n"
DIVIDE = "r8 = r2 / r0 (s)\n"


def words(line):
    directive, _ = line.strip().split(" ; ")
    values = directive.removeprefix(".short ").split(", ")
    return b"".join(pack("<H", int(value, 0)) for value in values)


def test_compare_and_length_come_from_the_compiler():
    for length in range(1, 5):
        body = [".Ltmp6:\n", "\t.loc\t1 2 3\n", ";APP\n", "\n"]
        body += ([SHIFT, DIVIDE] * 2)[:length]
        lines = [BRANCH, *body, TARGET]
        predicate(lines)
        assert words(lines[0]) == enc("if.eq.ri.s12", r=13, n=4096-24, t=length-1, e=0)
        assert lines[1:] == [*body, TARGET]


def test_reject_unexpected_control_flow_or_instruction(subtests):
    valid = [BRANCH, SHIFT, TARGET]
    for lines in ([], valid * 2, valid[:-1], [BRANCH, TARGET],
                  [BRANCH, *[SHIFT] * 5, TARGET],
                  [BRANCH.replace("-24", "2048"), SHIFT, TARGET],
                  [BRANCH.replace("-24", "-2049"), SHIFT, TARGET]):
        with subtests.test(lines=lines), pytest.raises(ValueError):
            predicate(lines)
    for line in ("goto .LBB2_9", ".LBB2_8:", ".short 0", "r1 = [r0]", "r2 = r1 << 2 || r4 = r5"):
        with subtests.test(line=line), pytest.raises(ValueError):
            predicate([BRANCH, SHIFT, line, TARGET])


def test_round_trip():
    assert words(assemble_line("r6 += 31")) == enc("add.ri.u5", r=6, n=31)
    assert words(assemble_line("r5 += r11")) == enc("add.rr", d=5, s=11)
    for line in ("r8 += 9", "r6 += 32", "r2 = r8 + 2"):
        assert assemble_line(line) == line
    assert assemble_line(".cfi_offset rets, -4") == "\t.cfi_offset 17, -4\n"
    assert assemble_line(".cfi_offset r9, -28") == "\t.cfi_offset 9, -28\n"


def test_local_release_requires_one_jump_and_a_measured_prefix():
    jump = "goto track_release\n"
    body = [BRANCH, DIVIDE, TARGET]
    assert "goto (track_load_step-42)" in assemble_step([jump, *body], 42)
    for size, count in ((0, 1), (11, 1), (42, 0), (42, 2)):
        with pytest.raises(ValueError):
            assemble_step([jump] * count + body, size)


def test_verify_actual_short_jump(elf, monkeypatch):
    with open(elf, "rb") as stream:
        linked = ELFFile(stream)
        verify_step(linked)
        monkeypatch.setattr("pi32v2_emu.encoding.enc", lambda *args, **fields: bytes(2))
        with pytest.raises(ValueError, match="does not reach track_release"):
            verify_step(linked)
