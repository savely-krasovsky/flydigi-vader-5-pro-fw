"""Check the instruction slots and groups included in coverage reports."""

import hashlib
import json
from types import SimpleNamespace

import pytest

import execution
from execution import Comparison, Run
from line_trace import instruction_addresses
from machine import FLASH

APP = b"reference"
ENTRY = Comparison("entry", 1, [[0, 2]])
QUEUE = Comparison("queue", 3, [[0, 4]], tws_queue=True)


@pytest.fixture(autouse=True)
def model(monkeypatch):
    """Six bytes of code, two of which no comparison is expected to reach."""
    monkeypatch.setattr(execution, "Machine", lambda **_: type("Model", (), {"cpu": None}))
    monkeypatch.setattr(execution, "parallel_slots", lambda cpu, seen: set())
    monkeypatch.setattr(execution, "reviewed_ranges", lambda cpu: [("guard", 4, 2)])
    monkeypatch.setattr(execution, "survey", lambda app: ({"Test": set(range(6))}, 3, 0))


@pytest.fixture
def elf(tmp_path):
    path = tmp_path / "si.elf"
    path.write_bytes(b"build")
    return path


def write(comparisons, elf):
    run = Run(elf, APP)
    run.write(comparisons)
    return json.loads(run.report.read_text())


def test_line_trace_includes_parallel_slots():
    # The trace gives just one PC per step. The next source line can start
    # in either the second or the third halfword, depending on slot one.
    code = {0x80: ("mov.rr.p", 2), 0x82: ("ld.w", 2), 0x84: ("nop", 2),
            FLASH: ("rsub.modimm.rri.p", 4), FLASH+4: ("st.w", 2)}
    cpu = SimpleNamespace(decode=code.__getitem__)
    machine = SimpleNamespace(cpu=cpu, ram_size=0x86, flash_code_end=FLASH+6,
                              visited={0x80, FLASH})
    assert set(instruction_addresses(machine)) == {0x80, 0x82, FLASH, FLASH+4}
    assert machine.visited == {0x80, FLASH}


def test_report(elf):
    report = write([ENTRY], elf)
    assert report["groups"] == {"entry": 1}
    assert report["instruction_bytes"] == 2
    assert report["elf_sha256"] == hashlib.sha256(b"build").hexdigest()
    assert report["mapped_bytes"] == 6
    assert report["areas"]["Test"]["unvisited_ranges"] == [[2, 6]]
    assert report["execution_limits"]["reviewed_bytes"] == 2
    assert report["execution_limits"]["other_ranges"] == [[2, 4]]
    assert report["isolated_tws_queue"]["additional_bytes"] == 0


def test_the_isolated_queue_counts_only_its_own_bytes_and_their_parallel_slots(elf, monkeypatch):
    monkeypatch.setattr(execution, "parallel_slots",
                        lambda cpu, seen: {4, 5} if 2 in seen else set())
    report = write([ENTRY, QUEUE], elf)
    assert report["instruction_bytes"] == 6
    assert report["execution_limits"]["reviewed_bytes"] == 0
    assert report["execution_limits"]["reasons"]["guard"]["observed"] == [[4, 6]]
    queue = report["isolated_tws_queue"]
    assert queue["groups"] == {"queue": 3}
    assert queue["cases"] == 3
    assert queue["instruction_bytes_without_queue"] == 2
    assert queue["additional_bytes"] == 4
    assert queue["ranges"] == [[2, 6]]


def test_lost_coverage_fails(elf, monkeypatch):
    monkeypatch.setattr(execution, "UNEXPLAINED_BYTES", 1)
    with pytest.raises(RuntimeError, match="used to miss"):
        write([ENTRY], elf)


def test_two_comparisons_need_two_names(elf):
    with pytest.raises(ValueError, match="same name"):
        write([ENTRY, ENTRY], elf)


def test_a_new_image_invalidates_the_report(elf):
    Run(elf, APP).write([ENTRY])
    run = Run(elf, APP)
    elf.write_bytes(b"new build")
    with pytest.raises(RuntimeError, match="changed"):
        run.write([ENTRY])
    assert not run.report.exists()
