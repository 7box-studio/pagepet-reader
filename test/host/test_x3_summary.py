"""Check the benchmark CSV against serial captures from both log formats."""
import csv
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


def summary(*captures):
    return subprocess.run([sys.executable, "tools/summarize_x3.py", *captures],
                          capture_output=True, text=True)


class SummaryTest(unittest.TestCase):
    def test_runs_and_operations_stay_separate(self):
        with tempfile.TemporaryDirectory() as folder:
            cold = Path(folder) / "cold, X3.log"
            warm = Path(folder) / "warm.log"
            cold.write_text(
                "[boot] free=10 largest=5\n"
                "[reader] catalog status=Ok time=30ms tables=20 parse=10\n"
                "[reader] layout spine=a status=OutOfMemory time=5ms arena=20 index=10\n"
                "[reader] layout spine=a status=Ok time=15ms arena=20 index=10\n"
                "[reader] chapter 1/2 page 1/4 render=40ms free=90 largest=80 action=open total=100ms\n")
            warm.write_text(
                "[reader] TXT fingerprint=7ms bytes=12000\n"
                "12:34:56 [reader] chapter 1/1 page 1/4 render=4ms free=80 largest=70 action=open total=12ms\n"
                "[reader] chapter 1/1 page 2/4 render=9ms free=60 largest=55 action=next total=10ms\n"
                "[reader] chapter 1/1 page 3/4 render=6ms free=70 largest=50 action=next total=15ms\n"
                "[reader] chapter 1/1 page 3/4 render=4ms free=30 largest=20 action=render total=4ms\n"
                "[reader] chapter 1/1 page 4/4 render=5ms free=25 largest=10\n")
            result = summary(cold, warm)
            self.assertEqual(result.returncode, 0, result.stderr)
            rows = list(csv.reader(io.StringIO(result.stdout)))
            self.assertEqual(rows[1:], [
                [str(cold), "catalog-Ok", "1", "30", "30", "", "", ""],
                [str(cold), "layout-OutOfMemory", "1", "5", "5", "", "", ""],
                [str(cold), "layout-Ok", "1", "15", "15", "", "", ""],
                [str(cold), "open", "1", "100", "100", "40", "90", "80"],
                [str(warm), "fingerprint", "1", "7", "7", "", "", ""],
                [str(warm), "open", "1", "12", "12", "4", "80", "70"],
                [str(warm), "next", "2", "12.5", "15", "9", "60", "50"],
                [str(warm), "render", "1", "4", "4", "4", "30", "20"],
                [str(warm), "legacy-render", "1", "5", "5", "5", "25", "10"],
            ])

    def test_invalid_capture_prevents_partial_report(self):
        with tempfile.TemporaryDirectory() as folder:
            good = Path(folder) / "good.log"
            bad = Path(folder) / "bad.log"
            page = "[reader] chapter 1/1 page 1/2 render=10ms free=20 largest=10"
            good.write_text(page)
            for line in ("[boot] free=20", page + " action=open", page + " action=open total=9ms"):
                bad.write_text(line)
                result = summary(good, bad)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(str(bad), result.stderr)
                self.assertEqual(result.stdout, "")


if __name__ == "__main__":
    unittest.main()
