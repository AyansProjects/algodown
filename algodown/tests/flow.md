---
project: flow
---

## Functions

```algodown
def forward_gcd(a: int, b: int) -> int:
    return gcd(a, b)

def gcd(a: int, b: int) -> int:
    while b != 0:
        remainder = a % b
        a = b
        b = remainder
    return a

def fibonacci(n: int) -> int:
    if n < 2:
        return n
    return fibonacci(n - 1) + fibonacci(n - 2)

def label(n: int) -> str:
    if n < 0:
        return "negative"
    elif n == 0:
        return "zero"
    else:
        return "positive"

def logged(n: int) -> int:
    print("visit", n)
    return n

def probe(n: int) -> bool:
    print("probe", n)
    return n != 0
```

## Main

```algodown
print(forward_gcd(84, 36), fibonacci(7))
print(label(-1), label(0), label(1))
total = 0
for n in range(9, 0, -2):
    if n == 5:
        continue
    if n == 1:
        break
    total += n
print("total", total)
print(-7 // 3, -7 % 3, 7 % -3, "text" == "text")
print(False and probe(4), True or probe(5), not 3 == 4)
print("calls", logged(1) + logged(2), logged(3))
print(logged(1) < logged(2) <= logged(2) != logged(3))
print(logged(4) < logged(3) < logged(99))
for edge in range(9223372036854775806, 9223372036854775807, 2):
    print(edge)
```
