---
project: observations
algodown: 0.2
---

# Mean of positive observations

## Data: readings

From `readings.csv`.

| column | type | rule |
|---|---|---|
| station | text | required |
| value | number | required |

## Functions

```algodown
def positive_mean() -> float:
    total = 0.0
    count = 0
    for row in readings:
        if row.value > 0.0:
            total += row.value
            count += 1
    if count == 0:
        raise Error("no positive observations")
    return total / count
```

## Test: Exclude nonpositive readings

1. Check that positive_mean() = 3.0.
