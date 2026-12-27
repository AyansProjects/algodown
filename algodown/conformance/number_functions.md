---
project: number_functions
---

Functions that only take and return numbers: the part of a program a GPU can run (GLSL, HLSL). Floor division
and remainder of negative numbers, int and float mixed, big ints, loops with every kind of step, early returns,
`break` and `continue`, and literal constants.

## Constants

- BIG: int = 5000000000
- RATE: float = 0.1
- LIMIT: int = 30
- STRICT: bool = True

## Functions

```algodown
def gcd(a: int, b: int) -> int:
    x = a
    y = b
    while y != 0:
        t = x % y
        x = y
        y = t
    return abs(x)

def floor_parts(a: int, b: int) -> int:
    return (a // b) * 1000 + a % b

def collatz_steps(n: int) -> int:
    steps = 0
    k = n
    while k != 1:
        if k % 2 == 0:
            k = k // 2
        else:
            k = 3 * k + 1
        steps += 1
    return steps

def is_prime(n: int) -> bool:
    if n < 2:
        return False
    i = 2
    while i * i <= n:
        if n % i == 0:
            return False
        i += 1
    return True

def count_primes(limit: int) -> int:
    count = 0
    for k in range(limit):
        if is_prime(k):
            count += 1
    return count

def stepped(start: int, stop: int, by: int) -> int:
    total = 0
    for i in range(start, stop, by):
        if i % 7 == 3:
            continue
        if total > 500:
            break
        total += i * i
    return total

def countdown() -> int:
    total = 0
    for i in range(10, 0, -3):
        total = total * 10 + i
    return total

def mean3(a: int, b: int, c: float) -> float:
    return (a + b + c) / 3

def ratio(a: int, b: int) -> float:
    return a / b

def lerp(a: float, b: float, t: float) -> float:
    return a + (b - a) * t

def clamp(x: float, lo: float, hi: float) -> float:
    return max(lo, min(x, hi))

def interest(principal: float, years: int) -> float:
    amount = principal
    for _ in range(years):
        amount = amount * (1 + RATE)
    return amount

def power_mod(base: int, exp: int, m: int) -> int:
    return (base ** exp) % m

def scaled(x: int) -> int:
    return x * BIG + LIMIT

def to_int(x: float) -> int:
    return int(x)

def sign(x: float) -> int:
    if x > 0:
        return 1
    elif x < 0:
        return -1
    return 0

def pick(flag: bool, a: int, b: int) -> int:
    return a if flag and STRICT else b

def mixed(n: int) -> float:
    acc = 0.0
    for i in range(1, n + 1):
        acc += i
        acc -= 0.5
        acc *= 1.0
    return acc + float(n) - n
```

## Main

```algodown
print(gcd(1071, 462), gcd(-12, 18), gcd(0, 5))
for a in [7, -7]:
    for b in [2, -2]:
        print(a, b, floor_parts(a, b))
print(collatz_steps(27), count_primes(LIMIT))
print(stepped(0, 30, 4), stepped(20, -5, -6), countdown())
print(mean3(1, 2, 4.5), ratio(1, 3), ratio(-7, 2), ratio(6, 3))
print(lerp(0.0, 10.0, 0.25), clamp(1.5, 0.0, 1.0), clamp(-2.0, -1.0, 1.0))
print(round(interest(1000.0, 3), 6), f"{interest(250.0, 10):.4f}")
print(power_mod(3, 13, 1000), power_mod(-2, 5, 7), scaled(3), scaled(-1))
print(to_int(3.99), to_int(-3.99), sign(-0.5), sign(2.0), sign(0.0))
print(pick(True, 1, 2), pick(False, 1, 2), mixed(4), 0.1 + 0.2)
```
