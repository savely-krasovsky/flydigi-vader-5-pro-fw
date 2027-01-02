"""Count the cases that agree and the factory instructions that they reach.

Every test here returns the number of cases of each kind and the offsets of
the instruction bytes that the factory image executed. The run reports both,
see the conftest.py above.
"""

import pytest

from trace_slots import byte_ranges


@pytest.hookimpl(tryfirst=True)
def pytest_pyfunc_call(pyfuncitem):
    names = pyfuncitem._fixtureinfo.argnames
    counts, offsets = pyfuncitem.obj(**{name: pyfuncitem.funcargs[name] for name in names})
    assert sum(counts.values()), "Nothing was compared"
    module = pyfuncitem.module.__name__
    pyfuncitem.user_properties.append(("comparison", dict(
        group=f"{module}.{pyfuncitem.name}", cases=sum(counts.values()),
        ranges=byte_ranges(offsets),
        tws_queue=pyfuncitem.get_closest_marker("tws_queue") is not None)))
    return True
