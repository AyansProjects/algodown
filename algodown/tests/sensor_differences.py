"""Measure how far the sensor routine differs between targets on the 1,000 written test vectors.

    python3 algodown/tests/sensor_differences.py --compiler algodown/build/algodown [--output FILE]

The routine's own spec gets a Main section that reads the vectors and prints every result in full precision.
"""
import argparse
import csv
import datetime
import itertools
import json
import pathlib
import platform
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
FLAGSHIP = ROOT / "docs/examples/flagship"
VECTORS = FLAGSHIP / "generated/sensor_core/python/test_vectors.csv"
TARGETS = ("python", "typescript", "go", "rust")
MAIN = """
## Main

```algodown
raw: list[float] = []
lines = read_text(arguments()[0]).strip().split("\\n")
for number in range(1, len(lines)):
    raw.append(float(lines[number].split(",")[0]))
calibrated, scores, alerts = Score(raw, [-0.35, 1.02, 0.0004])
for i in range(len(raw)):
    print(calibrated[i], scores[i], alerts[i])
```
"""
parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument("--compiler", required=True)
parser.add_argument("--output")
options = parser.parse_args()
compiler = str(pathlib.Path(options.compiler).resolve())
with VECTORS.open(newline="") as stream:
    wanted = [(float(r["expected_calibrated"]), float(r["expected_ewma"]), r["expected_alert"] == "true")
              for r in csv.DictReader(stream)]
results = {}
with tempfile.TemporaryDirectory(prefix="algodown-sensor-", ignore_cleanup_errors=True) as work:
    spec = pathlib.Path(work, "sensor_core.md")
    spec.write_bytes((FLAGSHIP / "sensor_core.md").read_bytes() + MAIN.encode())
    for target in TARGETS:
        run = subprocess.run([compiler, "run", str(spec), "--target", target, "-o", str(pathlib.Path(work, target)),
                              "--", str(VECTORS)], capture_output=True, text=True, timeout=600)
        if run.returncode:
            sys.exit(f"{target}: {run.stderr[-2000:]}")
        results[target] = [(float(a), float(b), c == "True") for a, b, c in map(str.split, run.stdout.splitlines())]
        if len(results[target]) != len(wanted):
            sys.exit(f"{target} printed {len(results[target])} results for {len(wanted)} vectors")


def cpu():
    if pathlib.Path("/proc/cpuinfo").exists():
        for line in pathlib.Path("/proc/cpuinfo").read_text().splitlines():
            if line.startswith("model name"):
                return line.partition(":")[2].strip()
    return platform.processor() or platform.machine()


def largest(first, second):
    if any(a[2] != b[2] for a, b in zip(first, second)):
        sys.exit("The alerts differ.")
    return max(max(abs(a[0] - b[0]), abs(a[1] - b[1])) for a, b in zip(first, second))


data = {
    "example": "sensor_core", "date": str(datetime.date.today()), "os": platform.platform(),
    "architecture": platform.machine(), "cpu_model": cpu(), "vectors": len(wanted),
    "reproduction_command": "python3 algodown/tests/sensor_differences.py --compiler algodown/build/algodown",
    "max_abs_difference_from_vectors": {t: largest(r, wanted) for t, r in results.items()},
    "pairwise_max_abs_difference": {f"{a}-{b}": largest(results[a], results[b])
                                    for a, b in itertools.combinations(TARGETS, 2)}}
text = json.dumps(data, indent=1) + "\n"
print(text, end="")
if options.output:
    pathlib.Path(options.output).write_bytes(text.encode())
