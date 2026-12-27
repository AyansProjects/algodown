---
project: theta_tourism_monthly
algodown: 0.1
profile: exact
---

# Forecast two years of monthly observations

SPDX-License-Identifier: MIT

Which parts of a series repeat every year, and which change over time?
This program uses the classical two-line Theta method. The scorer removes
the last 24 months before writing each training row. Each row in
`training.csv` starts with a series name followed by the observations in
chronological order. The program writes one line per forecast with the
series name, the horizon from 1 to 24 and the forecast.

1. Estimate the trend with a centred 12-month moving average. Average the
   two adjacent 12-month windows to centre each estimate on a month.
2. Average the ratio of each observation to its trend by seasonal position.
   Normalise the twelve factors to have mean one. Divide observations by
   their corresponding factors.
3. Fit a straight line to the adjusted series by least squares. Reserve its
   slope for the drift calculation.
4. For each smoothing parameter from 0.01 to 0.99 in steps of 0.01, use
   the first adjusted value as the initial level. Predict each following
   value before updating the level. Choose the smallest parameter that
   minimises the sum of squared one-step errors.
5. Combine the final smoothed level with half the linear drift. Restore
   seasonality for each of the next 24 months. Never update on a test value.

## Functions

```algodown
def seasonal_factors(y: list[float]) -> list[float]:
    ratios: list[float] = []
    counts: list[int] = []
    for month in range(12):
        ratios.append(0.0)
        counts.append(0)
    for i in range(6, len(y) - 6):
        window = 0.5 * (y[i - 6] + y[i + 6])
        for j in range(i - 5, i + 6):
            window += y[j]
        trend = window / 12.0
        assert trend > 0.0, "nonpositive centred moving average"
        m = i % 12
        ratios[m] = ratios[m] + y[i] / trend
        counts[m] = counts[m] + 1
    for k in range(12):
        ratios[k] = ratios[k] / float(counts[k])
        assert ratios[k] > 0.0, "nonpositive seasonal factor"
    scale = sum(ratios) / 12.0
    return [ratio / scale for ratio in ratios]

def slope(x: list[float]) -> float:
    centre = (float(len(x)) - 1.0) / 2.0
    average = sum(x) / float(len(x))
    numerator = 0.0
    denominator = 0.0
    for i in range(len(x)):
        delta = float(i) - centre
        numerator += delta * (x[i] - average)
        denominator += delta * delta
    return numerator / denominator

def forecast(name: str, y: list[float]) -> None:
    n = len(y)
    assert n >= 96, "need at least 96 training observations"
    factors = seasonal_factors(y)
    x = [y[i] / factors[i % 12] for i in range(n)]
    best_sse = 0.0
    best_level = 0.0
    best_alpha = 0.0
    for k in range(1, 100):
        alpha = float(k) / 100.0
        level = x[0]
        sse = 0.0
        for j in range(1, n):
            error = x[j] - level
            sse += error * error
            level += alpha * error
        if k == 1 or sse < best_sse:
            best_sse = sse
            best_level = level
            best_alpha = alpha
    # Geometric sum gives the drift adjustment for first-value initialisation.
    lag = 0.0
    for t in range(n):
        lag = 1.0 + (1.0 - best_alpha) * lag
    half_slope = 0.5 * slope(x)
    for h in range(1, 25):
        drift = half_slope * (float(h - 1) + lag)
        print(name, h, (best_level + drift) * factors[(n + h - 1) % 12])
```

## Main

```algodown
for line in read_text("training.csv").split("\n"):
    if line != "":
        fields = line.split(",")
        observations = [float(field) for field in fields[1:]]
        forecast(fields[0], observations)
```
