---
project: sensor_core
algodown: 0.1
---

# Calibrate a temperature sensor

SPDX-License-Identifier: MIT

1. Pass a batch of readings and the coefficients `[-0.35, 1.02, 0.0004]` to `Score`.
2. Calibrate each reading with $a_0 + a_1 x + a_2 x^2$.
3. Start the score at zero for each batch. Blend 5% of the absolute difference
   from 25.0 with 95% of the previous score.
4. Set the alert on the tenth consecutive score strictly above 0.75. Keep it
   set until the score returns to 0.75 or below.

The result contains three lists in input order. The first holds calibrated
temperatures, the second holds scores and the third holds alert flags.
An empty batch raises `EmptyInput`. A coefficient count other than three
raises `InvalidCoefficients`. A NaN or infinity in either list raises
`NonFiniteInput`. The finite check uses the fact that subtracting either
infinity or a NaN from itself gives NaN.

## Functions

```algodown
def Score(raw: list[float], coefficients: list[float]) -> tuple[list[float], list[float], list[bool]]:
    if len(raw) == 0:
        raise Error("EmptyInput")
    if len(coefficients) != 3:
        raise Error("InvalidCoefficients")
    for a in coefficients:
        if a - a != 0.0:
            raise Error("NonFiniteInput")
    calibrated: list[float] = []
    scores: list[float] = []
    alerts: list[bool] = []
    ewma = 0.0
    streak = 0
    for x in raw:
        if x - x != 0.0:
            raise Error("NonFiniteInput")
        value = coefficients[0] + coefficients[1] * x + coefficients[2] * x * x
        ewma = 0.05 * abs(value - 25.0) + 0.95 * ewma
        if ewma > 0.75:
            streak += 1
        else:
            streak = 0
        calibrated.append(value)
        scores.append(ewma)
        alerts.append(streak >= 10)
    return calibrated, scores, alerts
```
