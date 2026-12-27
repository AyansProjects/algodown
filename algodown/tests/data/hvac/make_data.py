"""Synthetic hourly HVAC readings for three buildings (for the example only)."""
from pathlib import Path

import numpy as np
import pandas as pd

rng = np.random.default_rng(7)
hours = pd.date_range("2026-01-01", periods=24 * 180, freq="h")
rows = []
for b, (size, base) in {"office_a": (1.0, 20), "office_b": (1.6, 30), "lab_c": (0.8, 45)}.items():
    day = hours.day_of_year.to_numpy()
    hod = hours.hour.to_numpy()
    seasonal = 8 - 14 * np.cos(2 * np.pi * (day - 15) / 365)
    temp = seasonal + 5 * np.sin(2 * np.pi * (hod - 9) / 24) + rng.normal(0, 2, len(hours))
    weekend = hours.day_of_week.to_numpy() >= 5
    working = (hod >= 8) & (hod <= 18) & ~weekend
    occ = np.where(working, rng.poisson(120 * size, len(hours)), rng.poisson(3, len(hours)))
    kwh = (base + 2.2 * size * np.clip(temp - 18, 0, None) + 1.8 * size * np.clip(16 - temp, 0, None)
           + 0.35 * occ + rng.normal(0, 4, len(hours)))
    df = pd.DataFrame({"building_id": b, "ts": hours, "outdoor_temp_c": temp.round(1),
                       "occupancy": pd.array(occ, dtype="Int64"), "kwh": kwh.round(2)})
    rows.append(df)
df = pd.concat(rows, ignore_index=True)
df.loc[rng.choice(len(df), 60, replace=False), "occupancy"] = pd.NA    # missing sensor values
df.loc[rng.choice(len(df), 5, replace=False), "kwh"] = 999.0            # meter glitches
out = Path(__file__).parent / "data" / "readings.csv"
out.parent.mkdir(exist_ok=True)
df.to_csv(out, index=False)
print(f"wrote {len(df):,} rows to {out}")
