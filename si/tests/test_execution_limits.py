"""Coverage accounting must never grant execution credit to a static analysis."""

import pytest

from context import Contexts
from execution_limits import classify, clock_skip
from machine import ELF, STRCMP


def test_clock_skip_matches_tick_start():
    si = Contexts(elf=ELF)
    si.tracing = True
    comparisons = []

    def compare(left, right, *_):
        comparisons.append((left, right, si.cpu.get_reg("rets")))
        return si.strcmp(left, right)

    si.hook(STRCMP, compare)
    si.call("tick_start")
    (left, right, pc), = comparisons
    assert left == right
    start, size = clock_skip(si.cpu, pc)
    assert size > 0
    assert start + size in si.visited
    assert si.visited.isdisjoint(range(start, start + size, 2))


def test_disjoint_reasons_and_partial_observations():
    mapped = set(range(18))
    seen = {0, 1, 4, 5, 8, 9}
    labels = [("guard", 2, 4), ("guard", 6, 2), ("table", 8, 2), ("loop", 12, 4)]
    result = classify(mapped, seen, labels)
    assert (result["reasons"]["guard"]
            == dict(bytes=4, ranges=[[2, 4], [6, 8]], observed=[[4, 6]]))
    assert result["reasons"]["table"] == dict(bytes=0, ranges=[], observed=[[8, 10]])
    assert result["reviewed_bytes"] == 8
    assert result["other_bytes"] == 4
    assert result["other_ranges"] == [[10, 12], [16, 18]]
    assert len(seen) + result["reviewed_bytes"] + result["other_bytes"] == len(mapped)


def test_invalid_annotations(subtests):
    for span in ((1, 2), (8, 1), (0, 0), (6, 4), (10, 2), (2, 4)):
        with subtests.test(span=span), pytest.raises(AssertionError):
            classify(set(range(8)), set(), [("first", 4, 2), ("second", *span)])
    with pytest.raises(AssertionError):
        classify({0, 1}, {0, 1, 2}, [])
