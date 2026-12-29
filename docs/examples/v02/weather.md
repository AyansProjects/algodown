---
project: weather
algodown: 0.2
---

# A mean with missing values

A station that sends no reading leaves its cell empty. The mean leaves those days out and says how many there are.

## Data: observations

From `weather.csv`.

| column | type | rule |
|---|---|---|
| station | text | required |
| day | whole number | 1..31 |
| celsius | number or nothing | |

## Functions

### known values

| input | type |
|---|---|
| station | text |

Gives a list of numbers.

1. Let *values*, list of numbers, be [].
2. For each *row* in *observations*:
   1. Let *celsius* be *row*.celsius.
   2. If *row*.station = *station* and *celsius* is not nothing, append *celsius* to *values*.
3. Return *values*.

### mean temperature

| input | type |
|---|---|
| station | text |

Gives a number.

1. Let *values* be known_values(*station*).
2. If the length of *values* = 0, raise "no readings for this station".
3. Return sum(*values*) / the length of *values*.

#### Tests

| station | expected | error |
|---|---|---|
| Harbour | 12 | |
| Old Town, north | 3 | |
| Airport | | no readings for this station |

### missing days

Gives a whole number.

1. Let *missing* be 0.
2. For each *row* in *observations*:
   1. If *row*.celsius is nothing, increase *missing* by 1.
3. Return *missing*.

#### Test: One day is missing

Check that missing_days() = 1.
