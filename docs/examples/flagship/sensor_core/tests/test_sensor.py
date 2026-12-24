# Source: sensor_core.md
import csv
import math
from pathlib import Path
import unittest

from sensor_core import MdcError, Score

COEFFICIENTS = [-0.35, 1.02, 0.0004]


class SensorTest(unittest.TestCase):
    def test_vectors(self):
        with Path(__file__).with_name("test_vectors.csv").open(newline="") as src:
            rows = list(csv.DictReader(src))
        self.assertEqual(len(rows), 1000)
        values, scores, alerts = Score([float(r["raw"]) for r in rows], COEFFICIENTS)
        self.assertEqual([len(values), len(scores), len(alerts)], [1000] * 3)
        for i, row in enumerate(rows):
            self.assertLessEqual(abs(values[i] - float(row["expected_calibrated"])), 1e-9, i)
            self.assertLessEqual(abs(scores[i] - float(row["expected_ewma"])), 1e-9, i)
            self.assertIs(alerts[i], {"true": True, "false": False}[row["expected_alert"]], i)
        print("E4 vectors", len(rows))

    def test_errors(self):
        def rejects(raw, coefficients, reason):
            with self.assertRaises(MdcError) as caught:
                Score(raw, coefficients)
            self.assertEqual(str(caught.exception), reason)

        rejects([], COEFFICIENTS, "EmptyInput")
        print("E4 passed EmptyInput")
        for bad in (math.nan, math.inf, -math.inf):
            rejects([25.0, bad], COEFFICIENTS, "NonFiniteInput")
            rejects([25.0], [1.0, bad, 0.0], "NonFiniteInput")
        print("E4 passed NonFiniteInput")
        for n in (0, 2, 4):
            rejects([25.0], [1.0] * n, "InvalidCoefficients")
        print("E4 passed InvalidCoefficients")

    def test_boundary(self):
        # The first EWMA equals 0.75. Ten subsequent high scores set the flag.
        _, scores, flags = Score([40.0] + [41.0] * 11 + [25.0] * 100, [0.0, 1.0, 0.0])
        self.assertEqual(scores[0], 0.75)
        self.assertEqual(flags[:12], [False] * 10 + [True, True])
        self.assertFalse(flags[-1])
        print("E4 passed boundary")
