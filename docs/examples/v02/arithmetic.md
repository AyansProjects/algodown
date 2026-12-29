---
project: arithmetic
algodown: 0.2
---

# Arithmetic

## Powers

### Function: square

| input | type |
|---|---|
| x | number |

Gives a number.

$$\text{square}(x) = x^2$$

#### Derivation

1. Draw a square with side length x.
2. Count the unit squares in its area.

#### Tests

| case | x | expected |
|---|---|---|
| Zero | 0 | 0 |
| Negative | -3 | 9 |

#### Test: Sign symmetry

1. For each *x* in [1.0, 2.0, 3.0]:
   1. Check that square(-*x*) = square(*x*).

### Function: cube

| input | type |
|---|---|
| x | number |

Gives a number.

Defined by *x* × square(*x*).

#### Test: Sign follows the input

1. For each *x* in [0.5, 1.0, 4.0]:
   1. Check that cube(-*x*) = -cube(*x*).

## Whole numbers

### Function: gcd

| input | type |
|---|---|
| a | whole number |
| b | whole number |

Gives a whole number.

1. While *b* ≠ 0:
   1. Let *r* be *a* mod *b*.
   2. Set *a* to *b*.
   3. Set *b* to *r*.
2. Return *a*.

#### Tests

| case | a | b | expected |
|---|---|---|---|
| Common factor | 48 | 18 | 6 |
| Coprime | 35 | 64 | 1 |
| Zero | 7 | 0 | 7 |

#### Test: Order does not matter

1. For each *a* from 1 to 12:
   1. For each *b* from 1 to 12:
      1. Check that gcd(*a*, *b*) = gcd(*b*, *a*).
      2. Check that *a* mod gcd(*a*, *b*) = 0.

## Polynomials

### Function: polynomial

| input | type |
|---|---|
| x | number |

Gives a number.

$$\text{polynomial}(x) = x^3 + x^2 + 1$$

#### Test: Agrees with the powers

1. Check that polynomial(2.0) = 13.0.
2. For each *x* in [-1.5, 0.0, 0.25, 3.0]:
   1. Check that polynomial(*x*) = cube(*x*) + square(*x*) + 1.0 ± 0.000001.
