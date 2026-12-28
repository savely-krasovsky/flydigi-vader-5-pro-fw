"""The BR23 input adapter must change only signed, non-wrapping count tests."""

import unittest

from sdk.counts import restore


def example(name, *, restored=False):
    comparison = "%0, 1" if restored else "%2, 0"
    return [f"define i1 @{name}(i32 %0) {{\n",
            "  %2 = add nsw i32 %0, -1\n",
            f"  %3 = icmp sgt i32 {comparison}\n",
            "  ret i1 %3\n", "}\n"]


class CountTests(unittest.TestCase):
    def test_restore_only_the_two_functions(self):
        source = example("bi_free") + example("other") + example("comp_right_shift")
        expected = (example("bi_free", restored=True) + example("other")
                    + example("comp_right_shift", restored=True))
        self.assertEqual(list(restore(source)), expected)

    def test_reject_changed_input(self):
        for altered in ([], example("bi_free") * 2,
                        [line.replace("add nsw", "add") for line in example("bi_free")],
                        [line.replace("sgt", "ugt") for line in example("bi_free")],
                        [line.replace("%2, 0", "%0, 0") for line in example("bi_free")]):
            with self.subTest(altered=altered), self.assertRaises(ValueError):
                list(restore(altered + example("comp_right_shift")))
