"""Coverage accounting must never grant execution credit to a static analysis."""

import unittest

from execution_limits import classify


class CoverageLimitsTests(unittest.TestCase):
    def test_disjoint_reasons_and_partial_observations(self):
        mapped = set(range(18))
        seen = {0, 1, 4, 5, 8, 9}
        labels = [("guard", 2, 4), ("guard", 6, 2), ("table", 8, 2), ("loop", 12, 4)]
        result = classify(mapped, seen, labels)
        self.assertEqual(result["reasons"]["guard"],
                         dict(bytes=4, ranges=[[2, 4], [6, 8]], observed=[[4, 6]]))
        self.assertEqual(result["reasons"]["table"], dict(bytes=0, ranges=[], observed=[[8, 10]]))
        self.assertEqual(result["reviewed_bytes"], 8)
        self.assertEqual(result["other_bytes"], 4)
        self.assertEqual(result["other_ranges"], [[10, 12], [16, 18]])
        self.assertEqual(len(seen) + result["reviewed_bytes"] + result["other_bytes"], len(mapped))

    def test_invalid_annotations(self):
        for span in ((1, 2), (8, 1), (0, 0), (6, 4), (10, 2), (2, 4)):
            with self.subTest(span=span), self.assertRaises(AssertionError):
                classify(set(range(8)), set(), [("first", 4, 2), ("second", *span)])
        with self.assertRaises(AssertionError):
            classify({0, 1}, {0, 1, 2}, [])
