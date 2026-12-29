---
project: loop_variables
---

Loops that use one variable name again, do not use their variable, or give it a new value.

## Functions

```algodown
def f(xs: list[int], d: dict[str, int]) -> int:
    n = 0
    for x in xs:
        n += x
    for x in xs:
        n += 1
    for k, v in d.items():
        n += v
    for k in d.keys():
        n += len(k)
    for k, v in d.items():
        n += len(k)
    for x in xs:
        x = x + 5
        n += x
    for i in range(0, 3):
        n += 1
    for i in range(0, 3):
        n += i
    s = 2
    for i in range(0, 6, s):
        n += 1
    for k, v in d.items():
        k += "z"
        v *= 2
        n += len(k) + v
    for c in "abc":
        c = c + "d"
        n += len(c)
    for x in xs:
        x = 1
    for v in d.values():
        while v > 0:
            v -= 1
            n += 1
    return n
```

## Main

```algodown
print(f([1, 2, 3], {"ab": 4}))
```
