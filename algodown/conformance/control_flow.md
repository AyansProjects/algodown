---
project: control_flow
---

Calls that can fail inside `elif` conditions, functions that end in if/else, match or `while True`.

## Enum: Mode

- FAST
- SLOW

## Functions

```algodown
def check(x: int) -> bool:
    if x < 0:
        raise Error(f"negative: {x}")
    return x % 2 == 0

def kind(x: int) -> str:
    if x > 100:
        return "big"
    elif x > 50 and check(x):
        return "even half"
    elif check(x) or x == 3:
        return "even or three"
    else:
        return "other"

def plain(x: int) -> str:
    if check(x):
        return "even"
    else:
        return "odd"

def by_mode(m: Mode, x: int) -> int:
    match m:
        case Mode.FAST:
            if check(x):
                return 1
            return 2
        case Mode.SLOW:
            return 3

def loop(x: int) -> int:
    n = x
    while True:
        if check(n):
            return n
        n += 1
```

## Main

```algodown
for x in [200, 60, 61, 4, 3, 5]:
    print(x, kind(x))
try:
    print(kind(-1))
except Error as e:
    print("error:", e.message)
print(plain(4), plain(3), by_mode(Mode.FAST, 2), by_mode(Mode.FAST, 3), by_mode(Mode.SLOW, 3))
print(loop(3))
```
