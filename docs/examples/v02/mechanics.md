---
project: experiment
algodown: 0.2
---

# Mechanics

## Assumptions

Motion is one-dimensional. Force is constant over each observation.
The scale reports grams. The equation uses kilograms.

## Function: displacement

| input | type | unit |
|---|---|---|
| speed | number | m/s |
| duration | number | s |

Gives a number in m.

Defined by *speed* × *duration*.

### Tests

From `motion.csv`.

## Function: acceleration

| input | type | unit |
|---|---|---|
| force | number | N |
| mass | number | kg |

Gives a number in m/s².

1. If *mass* ≤ 0.0, stop with the error "Mass must be positive".
2. Return *force* / *mass*.

### Test: Zero mass

1. Check that acceleration(10.0, 0.0) raises "Mass must be positive".

### Test: Scaling

1. For each *f* in [2.0, 5.0, 10.0]:
   1. Check that acceleration(2.0 × *f*, 4.0) is within 0.001 of acceleration(*f*, 2.0).

## Data: measurements

From `grams.csv`.

| column | type | unit | rule |
|---|---|---|---|
| force | number | N | required |
| mass | number | g | > 0 |
| observed | number | m/s² | required |

## Test: Experimental agreement

1. For each *row* in *measurements*:
   1. Check that acceleration(*row*.force, *row*.mass) = *row*.observed ± 0.01.

## Main

1. For each *row* in *measurements*:
   1. Print acceleration(*row*.force, *row*.mass).

## Output

```text
5.0
2.0
```
