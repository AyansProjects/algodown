---
project: braking
algodown: 0.2
---

# Braking distance

A library for [a host program](analyze.py). It has no Main. Its tests stay out of the build.

## Constants

| name | value | unit |
|---|---|---|
| GRAVITY | 9.81 | m/s² |

## Function: braking distance

| input | type | unit |
|---|---|---|
| speed | number | km/h |
| friction | number | 1 |

Gives a number in m.

1. If *friction* ≤ 0.0:
   1. Raise "Friction must be positive".
2. Return *speed*^2 / (2.0 × *friction* × *GRAVITY*).

### Tests

| case | speed | friction | expected | error | tolerance |
|---|---|---|---|---|---|
| Standing still | 0 | 0.7 | 0 | | |
| Dry road | 100 | 0.7 | 56.18 | | 0.01 |
| No grip | 50 | 0 | | Friction must be positive | |
