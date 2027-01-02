"""The factory code that a comparison of a clock name with itself skips."""

from context import Contexts
from execution_limits import clock_skip
from machine import STRCMP


def test_clock_skip(app):
    si = Contexts(app=app)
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
    # The comparisons of tick_start count what it reaches.
    return {"clock_skip": 1}, set()
