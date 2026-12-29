---
project: assignment_order
---

An assignment evaluates its value, then the target's object and index, once each. `+=` reads the target before the value.

## Class: Box

| field | type | default |
|---|---|---|
| n | int | 0 |
| xs | list[int] | |
| d | dict[str, int] | |

## Functions

```algodown
def at(b: Box, k: int) -> int:
    print("at", k)
    b.n += 1
    return k

def key(b: Box, k: str) -> str:
    print("key", k)
    b.n += 1
    return k

def tally(xs: list[int]) -> list[int]:
    out = [0, 0, 0]
    ys = copy(xs)
    while len(ys) > 1:
        out[ys.pop()] += len(xs)
    out[ys.pop()] = len(out) + 4
    return out

def same(b: Box) -> Box:
    print("same")
    return b
```

## Main

```algodown
b = Box([1, 2, 3], {"a": 1}, 0)
b.xs[at(b, 1)] += 5
b.xs[at(b, 2)] *= at(b, 2)
b.d[key(b, "a")] += 7
b.xs[at(b, 0)] = at(b, 9)
b.d[key(b, "z")] = at(b, 4)
same(b).n += 10
same(b).n = b.n + 1
same(b).xs[at(b, 1)] += b.n
b.xs[at(b, 0)] -= b.n
b.xs[at(b, 0)] //= 2
print(b.n, b.xs, b.d["a"], b.d["z"])
print(tally([0, 1, 2, 1, 2]))
```
