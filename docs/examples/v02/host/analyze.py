"""Compare measured braking distances with the library that Algodown builds from braking.md.

python3 analyze.py ALGODOWN RESULTS.csv

ALGODOWN is the compiler. It runs as a separate process with a list of arguments, so no shell reads them.
"""
import csv
import importlib
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent


def build(compiler, folder):
    subprocess.run([compiler, "build", HERE / "braking.md", "--library", "--target", "python", "-o", folder],
                   check=True, timeout=60, stdout=subprocess.DEVNULL)
    sys.path.insert(0, str(folder))
    return importlib.import_module("braking")


def main(compiler, results):
    with tempfile.TemporaryDirectory() as folder:
        library = build(compiler, Path(folder))
        with open(HERE / "runs.csv", encoding="utf-8", newline="") as source, \
                open(results, "w", encoding="utf-8", newline="") as target:
            writer = csv.writer(target, lineterminator="\n")
            writer.writerow(["run", "measured", "predicted", "agrees"])
            for row in csv.DictReader(source):
                measured = float(row["measured"])
                predicted = library.braking_distance(float(row["speed"]), float(row["friction"]))
                if not 0.0 < predicted < 1000.0:
                    sys.exit(f"{row['run']}: {predicted} m is not a braking distance")
                agrees = abs(predicted - measured) <= 0.03 * measured
                writer.writerow([row["run"], measured, round(predicted, 2), "yes" if agrees else "no"])


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(*sys.argv[1:])
