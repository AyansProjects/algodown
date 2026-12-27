---
project: try_and_constants
---

## Constants

- PI: float = 3.14
- TWO_PI: float = PI * 2
- NAME: str = "x"

## Functions

```algodown
def f(x: int) -> int:
    if x < 0:
        raise Error("neg")
    return x

def g(n: int) -> int:
    total = 0
    for i in range(n):
        try:
            v = f(i - 2)
            total += v
        except Error as e:
            total += 100
            if i > 5:
                break
    return total
```

## Main

```algodown
y = 0
z = [0]
try:
    y = f(3)
    z = [1, 2]
    y = f(-1)
except Error as e:
    z.append(y)
print(y, z, g(4), TWO_PI)
```
