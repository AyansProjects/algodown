"""MIT. The synthetic CSV produced by this script is dedicated under CC0-1.0."""
import csv
from decimal import Decimal as D, localcontext
from pathlib import Path
import random

SEED = 20261212
HEADER = ("raw", "expected_calibrated", "expected_ewma", "expected_alert")


def generate(destination):
    # Alternate settled readings, sustained drift and short excursions.
    # Integer thousandths avoid platform-specific random floating-point formatting.
    rng = random.Random(SEED)
    with localcontext() as ctx, Path(destination).open("w", newline="", encoding="ascii") as output:
        ctx.prec = 48
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(HEADER)
        history = D(0)
        consecutive = 0
        for i in range(1000):
            phase = i % 200
            center = 24620
            if 40 <= phase < 85:
                center += 3000
            elif 135 <= phase < 165:
                center -= 2700
            elif 10 <= phase < 15:
                center += 1900
            x = D(center + rng.randint(-180, 180)) / 1000
            value = (D("0.0004") * x + D("1.02")) * x - D("0.35")
            history += (abs(value - 25) - history) / 20
            consecutive = consecutive + 1 if history > D("0.75") else 0
            writer.writerow((f"{x:.3f}", f"{value:.12f}", f"{history:.15f}",
                             "true" if consecutive >= 10 else "false"))


if __name__ == "__main__":
    generate(Path(__file__).with_name("test_vectors.csv"))
