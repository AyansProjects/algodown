---
project: gpu
---

Numeric device functions with a host wrapper that formats a result.

## Constants

- LIMIT: int = 10
- SCALE: float = 2.5
- STRICT: bool = True
- OFFSET: int = -3

## Functions

```algodown
def forward(a: int, b: int) -> int:
    return gcd(a, b) + OFFSET

def gcd(a: int, b: int) -> int:
    while b != 0:
        remainder = a % b
        a = b
        b = remainder
    return a

def floors(a: int, b: int) -> int:
    return a // b * 100 + a % b

def stepped(start: int, stop: int, step: int) -> int:
    total: int = 0
    for i in range(start, stop, step):
        if i == 4:
            continue
        total = total * 3 + i
    return total

def countdown(n: int) -> int:
    total: int = 0
    for i in range(n, 0, -2):
        i = i * 10
        total += i
        if total > 150:
            break
    return total

def mixed(n: int, x: float) -> float:
    half: float = n / 4
    return half * SCALE + x - min(n, LIMIT) + max(x, 0.5) + abs(-x) + abs(n - 20)

def between(n: int) -> bool:
    return 0 < twice(n) <= LIMIT and STRICT

def twice(n: int) -> int:
    return n * 2

def powered(n: int) -> int:
    return n ** 3 - 2 ** n
```

## Host Functions

```algodown
def describe_twice(n: int) -> str:
    return "twice is " + str(twice(n))
```

## Main

```algodown
print(forward(84, 36), floors(-7, 2), floors(7, -2), floors(-9, 3))
print(stepped(0, 10, 1), stepped(1, 12, 3), stepped(10, -5, -4), stepped(3, 3, 1))
print(countdown(9), countdown(4))
print(mixed(5, 1.5), mixed(30, -2.0))
print(between(3), between(6), between(0))
print(powered(4), powered(0))
print(describe_twice(21))
```
