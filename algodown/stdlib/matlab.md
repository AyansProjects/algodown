---
project: matlab
---

# matlab: MATLAB's behaviour where it differs from the language's

What `algodown import` uses when it converts MATLAB code, and what anyone porting MATLAB by hand may want:
MATLAB's rounding, remainder, ranges, `[m, i] = max(a)`, and the way `disp` and `%g` show numbers.
Write `use: matlab` in a spec's front matter to call these.

## Functions

Numbers.

```algodown
def mround(x: float) -> int:
    """MATLAB round: halves go away from zero (the language's round() goes to even)."""
    if x >= 0:
        return floor(x + 0.5)
    return -floor(-x + 0.5)

def rem(a: float, b: float) -> float:
    """MATLAB rem: the remainder has the sign of a (the language's % takes the sign of b, like MATLAB mod)."""
    return a - b * float(int(a / b))

def colon(start: float, step: float, stop: float) -> list[float]:
    """MATLAB `start:step:stop`."""
    n = floor((stop - start) / step + 1e-10) + 1
    return [start + k * step for k in range(n)]

def argmax(a: list[float]) -> tuple[float, int]:
    """[m, i] = max(a): the largest value and its (1-based) position."""
    best = 0
    for i in range(1, len(a)):
        if a[i] > a[best]:
            best = i
    return a[best], best + 1

def argmin(a: list[float]) -> tuple[float, int]:
    """[m, i] = min(a): the smallest value and its (1-based) position."""
    best = 0
    for i in range(1, len(a)):
        if a[i] < a[best]:
            best = i
    return a[best], best + 1
```

Text.

```algodown
def drop_zeros(s: str) -> str:
    """Trailing zeros after a decimal point, and then the point itself, removed."""
    if s.find(".") < 0:
        return s
    while s.endswith("0"):
        s = s[:len(s) - 1]
    if s.endswith("."):
        s = s[:len(s) - 1]
    return s

def pad(s: str, width: int) -> str:
    """s right-aligned in `width` characters (printf `%5d`)."""
    while len(s) < width:
        s = ' ' + s
    return s

def disp_num(x: float) -> str:
    """A number the way MATLAB disp() shows it (format short)."""
    if x == float(int(x)) and abs(x) < 1e9:
        return str(int(x))
    return f'{x:.4f}'

def disp_vec(a: list[float]) -> str:
    return '   '.join([disp_num(x) for x in a])
```

## Main

```algodown
print(mround(2.5), mround(-2.5), mround(0.49), round(2.5))
print(rem(-7.0, 3.0), rem(7.0, -3.0), -7.0 % 3.0)
print(colon(1.0, 0.5, 3.0), colon(5.0, -2.0, 0.0))
m, i = argmax([3.0, 9.0, 2.0, 9.0])
n, j = argmin([3.0, 9.0, 2.0, 9.0])
print(m, i, n, j)
print(drop_zeros("1.2500"), drop_zeros("3.000"), drop_zeros("120"), "[" + pad("42", 5) + "]")
print(disp_num(3.0), disp_num(2.5), disp_vec([1.0, 0.5, -2.25]))
```
