---
project: behavior
algodown: 0.2
---

# What a test run must tell apart

Every case whose name starts with `must fail` has to be reported as failed, and every other case as passed.
v02.py and v02_targets.py read the names, so a runner that skips or forgives a check is caught on every target.

## Constants

| name | value | unit |
|---|---|---|
| GRAVITY | 9.81 | m/s² |

## Functions

### half

> A description, which is not a step.

| input | type |
|---|---|
| x | number |

Gives a number.

1. If *x* < 0.0:
   1. Raise "negative".
2. Return *x* / 2.0.

#### Notes

1. Return 7.
2. This list is documentation.

### echo

| input | type |
|---|---|
| words | text |

Gives a text.

1. Return *words*.

### keep

| input | type | default |
|---|---|---|
| n | whole number | |
| add | whole number | 0 |

Gives a whole number.

1. Return *n* + *add*.

### quotient

| input | type |
|---|---|
| n | whole number |

Gives a whole number.

1. Return *n* mod *n*.

### opposite

| input | type |
|---|---|
| flag | true or false |

Gives true or false.

1. Return not *flag*.

### weight

| input | type | unit |
|---|---|---|
| mass | number | kg |

Gives a number in N.

Defined by *mass* × *GRAVITY*.

### kinetic energy

| input | type | unit |
|---|---|---|
| m | number | g |
| v | number | km/h |

Gives a number in J.

$$\text{kinetic energy}(m, v) = \frac{1}{2} m v^2$$

## Class: Tank

| field | type | unit |
|---|---|---|
| volume | number | L |
| area | number | m² |

### depth

Gives a number in cm.

1. Return *self*.volume / *self*.area.

#### Tests

| self.volume | self.area | expected | tolerance |
|---|---|---|---|
| 1000 | 1 | 100 | 0.000001 |

#### Test: must fail wrong depth

Check that Tank(1000.0, 1.0).depth() = 1.0.

## Tests: half

| case | x | expected | error | tolerance | relative_tolerance |
|---|---|---|---|---|---|
| exact | 4 | 2 | | | |
| near | 3 | 1.4 | | 0.2 | |
| percent | 200 | 101 | | | 0.01 |
| rejects | -1 | | negative | | |
| must fail value | 4 | 3 | | | |
| must fail tolerance | 3 | 1.4 | | 0.05 | |
| must fail wrong error | -1 | | other | | |
| must fail no error | 1 | | negative | | |
| must fail unexpected error | -1 | 1 | | | |
| after the failures | 8 | 4 | | | |

## Tests: echo

| words | expected |
|---|---|
| | |
| two words | two words |
| café ± ß 日本 | café ± ß 日本 |
| $HOME `x` "q" 'a' %d {b} \n | $HOME `x` "q" 'a' %d {b} \n |

## Tests: keep

| n | add | expected |
|---|---|---|
| 9223372036854775807 | 0 | 9223372036854775807 |
| -9223372036854775808 | 0 | -9223372036854775808 |
| 007 | 1 | 8 |

### Large and close

| n | add | expected | tolerance | relative_tolerance |
|---|---|---|---|---|
| 9007199254740993 | 0 | 9007199254740992 | 1 | |
| 9007199254740993 | 0 | 9007199254740992 | | 0.01 |
| 9223372036854775807 | 0 | 9223372036854775806 | 1.5 | |
| 9223372036854775807 | 0 | -9223372036854775808 | 18446744073709551616 | |
| 100 | 7 | 100 | 7 | |

### Large and apart

| case | n | add | expected | tolerance | relative_tolerance |
|---|---|---|---|---|---|
| must fail by one | 9007199254740993 | 0 | 9007199254740992 | 0.1 | |
| must fail relative | 9007199254740993 | 0 | 9007199254740992 | | 0.00000000000000001 |
| must fail at the end of the range | 9223372036854775807 | 0 | -9223372036854775808 | 9223372036854775807 | |
| must fail small | 100 | 8 | 100 | 7.9 | |

## Functions

```algodown
def millions(n: int) -> int:
    return n // 1000000

def after_millions(n: int) -> int:
    return n % 1000000

def after_largest(n: int) -> int:
    return n % 9223372036854775807
```

## Test: large numbers in steps

1. Check that keep(9007199254740993) = 9007199254740992 ± 1.
2. Check that keep(-9007199254740993) is within 1 of -9007199254740992.
3. Check that keep(9007199254740993) is within 1% of 9007199254740992.
4. Check that keep(0) is within 100% of 9007199254740993.
5. Check that is_close(keep(-1), 9007199254740995, 0.0, 1.0) = false.
6. Check that keep(129) is within 29% of 100.
7. Check that millions(-9223372036854775807) = -9223372036855.
8. Check that after_millions(-9223372036854775807) = 224193.
9. Check that after_largest(1) = 1.

## Test: must fail large numbers in steps

Check that keep(9007199254740993) = 9007199254740992 ± 0.5.

## Test: must fail a percentage of large numbers

Check that keep(-9007199254740993) is within 0% of -9007199254740992.

## Tests: opposite

| flag | expected |
|---|---|
| true | false |
| false | true |

## Test: default input

Check that keep(4) = 4.

## Test: must fail division

Check that quotient(0) = 0.

## Test: must fail division caught

Check that quotient(0) raises "division by zero".

## Test: several errors

1. Check that half(-1.0) raises "negative".
2. Check that half(-2.0) raises "negative".
3. Check that half(2.0) = 1.0.

## Test: must fail nothing checked

1. For each *i* from 1 to 0:
   1. Check that *i* = 1.

## Test: must fail inside a handler

```algodown
try:
    assert half(2.0) == 5.0, "own words"
except Error as e:
    print("caught")
assert True
```

## Test: tolerance limits

1. Check that 0.0 = 0.25 ± 0.25.
2. Check that -1.0 is within 0.5 of -1.5.
3. Check that 99.0 is within 1% of 100.0.
4. Check that -99.0 is within 1% of -100.0.
5. Check that 0.0 is within 5% of 0.0.
6. Check that is_close(1.0, 1.0 + 1.0e-12).
7. Check that is_close(0.0, 0.001, 0.01, 0.0).
8. Check that 1.0e300 is within 1% of 1.0e300.

## Test: must fail outside a percentage

Check that 98.9 is within 1% of 100.0.

## Test: must fail negative tolerance

1. Let *t* be -0.5.
2. Check that is_close(1.0, 1.0, *t*, 0.0).

## Test: units convert

1. Check that weight(2.0) = 19.62 ± 0.000001.
2. Check that kinetic_energy(2000.0, 36.0) = 100.0 ± 0.000001.

## Test: must fail units

Check that weight(2.0) = 19.0 ± 0.1.

## Data: readings

| column | type | unit | rule |
|---|---|---|---|
| station | text | | required |
| mass | number or nothing | g | > 0 |
| count | whole number | | required |
| good | true or false | | required |

| station | mass | count | good |
|---|---|---|---|
| 001 | 1500 | 3 | true |
| "é", x | | -4 | false |

## Test: typed rows

1. Let *n* be 0.
2. For each *r* in *readings*:
   1. Let *mass* be *r*.mass.
   2. If *mass* is nothing:
      1. Check that *r*.station = "\"é\", x".
      2. Check that not *r*.good.
      3. Increase *n* by *r*.count.
   3. Otherwise:
      1. Check that weight(*mass*) = 14.715 ± 0.000001.
      2. Check that *r*.station = "001".
3. Check that *n* = -4.

## Tests

### Data: pairs

From `pairs.csv`.

### Rows of a file are text

1. Check that the length of *pairs* = 3.
2. Check that the *name* of item 1 of *pairs* = "001".
3. Check that the *note* of item 1 of *pairs* = "a \"quoted\", note".
4. Check that the length of the *note* of item 2 of *pairs* = 9.
5. Check that the *note* of item 3 of *pairs* = "".
