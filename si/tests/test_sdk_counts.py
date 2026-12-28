"""The BR23 input adapter must change only signed, non-wrapping count tests."""

import pytest

from sdk.counts import restore


def example(name, *, restored=False):
    comparison = "%0, 1" if restored else "%2, 0"
    return [f"define i1 @{name}(i32 %0) {{\n",
            "  %2 = add nsw i32 %0, -1\n",
            f"  %3 = icmp sgt i32 {comparison}\n",
            "  ret i1 %3\n", "}\n"]


def test_restore_only_the_two_functions():
    source = example("bi_free") + example("other") + example("comp_right_shift")
    expected = (example("bi_free", restored=True) + example("other")
                + example("comp_right_shift", restored=True))
    assert list(restore(source)) == expected


def test_reject_changed_input(subtests):
    for altered in ([], example("bi_free") * 2,
                    [line.replace("add nsw", "add") for line in example("bi_free")],
                    [line.replace("sgt", "ugt") for line in example("bi_free")],
                    [line.replace("%2, 0", "%0, 0") for line in example("bi_free")]):
        with subtests.test(altered=altered), pytest.raises(ValueError):
            list(restore(altered + example("comp_right_shift")))
