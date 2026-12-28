"""Keep the calls of component.elf and of the TWS queue apart in the report."""

import hashlib
import json

import pytest

import execution
from execution import Comparison, Run

from research import regions
from tools.layout import FLASH, Range

APP = b"reference"
ENTRY = Comparison("entry", 1, [[0, 2]])
STAGE = Comparison("stage", 2, [[2, 4]], stage=True)
QUEUE = Comparison("queue", 3, [[0, 4]], tws_queue=True)


@pytest.fixture(autouse=True)
def model(monkeypatch):
    """Six bytes of code, two of which no comparison is expected to reach."""
    monkeypatch.setattr(execution, "Machine", lambda **_: type("Model", (), {"cpu": None}))
    monkeypatch.setattr(execution, "parallel_slots", lambda cpu, seen: set())
    monkeypatch.setattr(execution, "reviewed_ranges", lambda cpu: [("guard", 4, 2)])
    monkeypatch.setattr(execution, "survey", lambda app: ({"Test": set(range(6))}, 3, 0))


@pytest.fixture
def images(tmp_path):
    paths = [tmp_path / f"{name}.elf" for name in ("layout", "component", "application")]
    for path in paths:
        path.write_bytes(path.name.encode())
    return paths


def write(comparisons, elf, component=None):
    run = Run(elf, APP, component)
    run.write(comparisons)
    return json.loads(run.report.read_text())


def test_only_public_calls_count_for_the_application(images):
    layout, component, application = images
    placed = write([ENTRY, STAGE], layout, component)
    standalone = write([ENTRY], application)
    assert placed["groups"] == {"entry": 1, "stage": 2}
    assert placed["stages"] == {"stage": 2}
    assert placed["gamepad_stage_cases"] == 2
    assert placed["cases"] == 3
    assert placed["instruction_bytes"] == 4
    assert standalone["groups"] == {"entry": 1}
    assert standalone["gamepad_stage_cases"] == 0
    assert standalone["instruction_bytes"] == 2
    assert standalone["elf_sha256"] == hashlib.sha256(application.read_bytes()).hexdigest()
    assert "component" not in standalone
    assert standalone["mapped_bytes"] == 6
    assert standalone["areas"]["Test"]["unvisited_ranges"] == [[2, 6]]
    assert standalone["execution_limits"]["reviewed_bytes"] == 2
    assert standalone["execution_limits"]["other_ranges"] == [[2, 4]]
    assert standalone["isolated_tws_queue"]["additional_bytes"] == 0


def test_the_isolated_queue_counts_only_its_own_bytes_and_their_parallel_slots(images, monkeypatch):
    monkeypatch.setattr(execution, "parallel_slots",
                        lambda cpu, seen: {4, 5} if 2 in seen else set())
    report = write([ENTRY, QUEUE], images[2])
    assert report["instruction_bytes"] == 6
    assert report["execution_limits"]["reviewed_bytes"] == 0
    assert report["execution_limits"]["reasons"]["guard"]["observed"] == [[4, 6]]
    queue = report["isolated_tws_queue"]
    assert queue["groups"] == {"queue": 3}
    assert queue["cases"] == 3
    assert queue["instruction_bytes_without_queue"] == 2
    assert queue["additional_bytes"] == 4
    assert queue["ranges"] == [[2, 6]]


def test_two_comparisons_need_two_names(images):
    with pytest.raises(ValueError, match="same name"):
        write([ENTRY, ENTRY], images[2])


def test_a_new_image_invalidates_the_report(images):
    run = Run(images[2], APP)
    run.write([ENTRY])
    run = Run(images[2], APP)
    images[2].write_bytes(b"new build")
    with pytest.raises(RuntimeError, match="changed"):
        run.write([ENTRY])
    assert not run.report.exists()


def test_verify_binds_the_reports_to_the_current_images(images, tmp_path, monkeypatch):
    monkeypatch.setenv("SI_RAM_ORDER", "1")
    layout, component, application = images
    queue = Comparison("queue", 3, [[2, 4]], tws_queue=True)
    stage = Comparison("stage", 2, [[0, 2]], stage=True)
    placed = write([ENTRY, queue, stage], layout, component)
    standalone = Run(application, APP)
    standalone.write([ENTRY, queue])

    layout.with_suffix(".bin").write_bytes(APP)
    binary = application.with_suffix(".bin")
    binary.write_bytes(b"standalone")
    monkeypatch.setattr("tools.image.build", lambda path: APP if path == layout else b"standalone")
    monkeypatch.setattr(regions, "Machine", execution.Machine)
    monkeypatch.setattr(regions, "parallel_slots", lambda cpu, seen: set())
    spans = [Range(FLASH, FLASH + 4, ".text.entry", "exact")]
    monkeypatch.setattr("tools.layout.ranges", lambda sdk: spans)

    def verify(**changes):
        rows = [dict(section=r.section, address=r.start, offset=r.offset, size=r.size,
                     status="exact", placed_bytes=r.size, different_bytes=0) for r in spans]
        flat = dict(sha256=hashlib.sha256(APP).hexdigest(), equal_bytes=len(APP), different_bytes=0)
        matches = dict(flat_image=flat, ranges=rows, counts=dict(exact=len(rows)))
        return regions.verify_reports(APP, tmp_path, {"Test": set(range(6))}, matches,
                                      placed | changes)

    summary = verify()
    assert summary["application"]["all"]["complete"] == 1
    assert summary["application"]["without_tws_queue"]["complete"] == 0
    with pytest.raises(AssertionError, match="Incomplete"):
        verify(ordered_ram=False)
    with pytest.raises(AssertionError, match="Stale"):
        verify(component_sha256="old")
    with pytest.raises(AssertionError, match="Isolated TWS"):
        verify(isolated_tws_queue=placed["isolated_tws_queue"] | dict(cases=0))
    with pytest.raises(AssertionError, match="test groups disagree"):
        verify(groups={"stage": 2})
    original = standalone.report.read_text()
    standalone.report.write_text(json.dumps(json.loads(original) | dict(areas={})))
    with pytest.raises(AssertionError, match="standalone instruction map"):
        verify()
    standalone.report.write_text(original)
    binary.write_bytes(b"old binary")
    with pytest.raises(AssertionError, match="Stale binary"):
        verify()
    binary.write_bytes(b"standalone")
    spans[:] = [Range(FLASH, FLASH + 2, ".text.first", "exact"),
                Range(FLASH + 2, FLASH + 4, ".text.queue_only", "exact")]
    with pytest.raises(AssertionError, match="without_tws_queue.*queue_only"):
        verify()
