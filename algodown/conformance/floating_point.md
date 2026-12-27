---
project: floating_point
---

Every `*`, `+` and `-` on floats rounds once, as IEEE 754 says and Python does. A compiler that fuses `a * b + c`
into one rounding (C and C++ by default, Go on ARM) prints different digits here; so does one that merges the
constants `0.0` and `-0.0`, and a language that works out floats holding whole numbers with integer instructions
(Perl), which keeps results above 2^53 exact and loses the sign of zero.

## Functions

```algodown
def multiply_add(a: float, b: float, c: float) -> float:
    return a * b + c

def product_error(a: float, b: float) -> float:
    p = a * b
    return a * b - p

def dot(a: float, b: float, c: float, d: float) -> float:
    return a * b + c * d

def split_high(a: float) -> float:
    t = 134217729.0 * a
    return t - (t - a)

def negate(x: float) -> float:
    return -x

def horner(x: float) -> float:
    return ((0.1 * x + 0.2) * x + 0.3) * x + 0.4
```

## Main

```algodown
zero = 0.0
print(multiply_add(0.1, 10.0, -1.0), multiply_add(1.0 / 3.0, 3.0, -1.0))
print(product_error(0.1, 0.1), product_error(1.0 / 3.0, 3.0))
print(dot(0.1, 0.1, -0.1, 0.1), dot(1e+16, 1.0000000000000002, -1e+16, 1.0))
print(split_high(0.1), split_high(1.0 / 3.0))
print(negate(zero), negate(-0.0), zero, -0.0, 0.0 * -1.0)
print(horner(0.7), horner(-1.3))
a = float("94906267.0")
big = float("9007199254740992.0")
print(a * a, a * a - 9007199515875288.0, big + 1.0 - big, big + 3.0 - big, big - 1.0 + 2.0 - big)
if zero == 0.0:
    print(-zero, -(zero * a), zero - zero, -zero - zero, -zero + -zero)
```
