---
project: basics
---

The first program a new language pack should pass: functions, numbers, strings, booleans, `if`, `while`,
`for ... in range(...)` and `print`, and none of the optional features (no lists, classes or errors).
Integer division and remainder round toward negative infinity, as in Python; floats print in their shortest
round-trip form.

## Functions

```algodown
def gcd(a: int, b: int) -> int:
    while b != 0:
        r = a % b
        a = b
        b = r
    return a

def collatz_steps(n: int) -> int:
    steps = 0
    while n != 1:
        if n % 2 == 0:
            n = n // 2
        else:
            n = 3 * n + 1
        steps += 1
    return steps

def describe(x: float) -> str:
    if x < 0.0:
        return "negative"
    elif x == 0.0:
        return "zero"
    return "positive"

def repeat(s: str, n: int) -> str:
    out = ""
    for i in range(n):
        if i > 0:
            out += "-"
        out += s
    return out
```

## Main

```algodown
print(gcd(84, 36), gcd(17, 5))
print(collatz_steps(27))
print(7 // 2, -7 // 2, 7 % 3, -7 % 3, 2 ** 10)
print(7 / 2, 0.1 + 0.2, 1.0 / 3.0, 1e21, 2.5e-7)
print(describe(-1.5), describe(0.0), describe(2.0))
print(repeat("ab", 3), len("héllo"), "x" * 3)
print(True and not False, 3 < 4 <= 4, abs(-3), max(2, 9), min(2.5, 1.5))
total = 0
for k in range(1, 11):
    if k % 3 == 0:
        continue
    total += k
print(f"total={total} half={total / 2} round={round(2.675, 2)}")
```
