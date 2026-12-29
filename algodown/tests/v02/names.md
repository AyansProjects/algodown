---
project: names
algodown: 0.2
---

Names that are free in Algodown and reserved in some target. Each pack has to rename them.

## Class: Item

| field | type |
|---|---|
| default | whole number |
| new | text |
| held | list of whole numbers |

```algodown
def parts(self) -> list[int]:
    return [self.default, 4]

def table(self) -> dict[str, int]:
    return {"a longer key than a short string holds": self.default}

def delete(self, void: int) -> int:
    return self.default + void
```

## Class: Sub extends Item

| field | type |
|---|---|
| var | whole number |

## Record: Note

| field | type | default |
|---|---|---|
| description | text | "d" |
| hash | text | "h" |
| constructor | text | "c" |
| tags | list of text | [] |

## Class: Plain

| field | type | default |
|---|---|---|
| finalize | whole number | 1 |

```algodown
def constructor(self) -> int:
    self.finalize += 1
    return self.finalize

def initialize(self) -> int:
    return self.finalize * 10

def new(self, n: int) -> int:
    return self.finalize + n

def notify(self) -> int:
    return self.finalize - 1
```

## Functions

```algodown
def let(function: Callable[[int], int], typeof: int = 4) -> int:
    return function(typeof)

def static(case: int) -> int:
    return case * 2

def export(enum: dict[str, int]) -> int:
    this = 0
    for package, public in enum.items():
        this += public + len(package)
    for switch in range(3):
        this += switch
    try:
        raise Error("abc")
    except Error as throw:
        this += len(throw.message)
    return this

def inspect(n: int) -> int:
    return n + 1

def sys(n: int) -> int:
    return n * 2

def scaled(XS: list[int], K: int) -> list[int]:
    ys = [X * K for X in XS if X > 1]
    ys.append(K)
    return ys

def hypot(a: float, b: float) -> float:
    return a + b

def cbrt(n: int) -> int:
    return n

def write(n: int) -> int:
    return n + 1

def die(n: int) -> int:
    return n + 2

def include(mdc: int) -> int:
    return mdc + 3

def math(list: list[int], N: int) -> int:
    total = 0
    for X in copy(list):
        total += X * N
    for i in range(N):
        total += i
    return total

def mergesort(D: dict[str, int]) -> int:
    total = 0
    for KEY, VALUE in D.items():
        total += VALUE + len(KEY)
    return total

def total_of(xs: list[int]) -> int:
    sum = sum(xs)
    max = max(xs)
    return sum * max

def unhandled(start: int, other: int) -> int:
    seen = ""
    code = 0
    try:
        code = start + 1
    except Error as e:
        seen = e.message
        code = other
    return code + len(seen)
```

## Main

```algodown
arguments = Sub(1, "a", [7, 8], 3)
print(arguments.delete(2), arguments.var, arguments.new)
print(let(static), let(lambda catch: catch + 1))
print(export({"a": 1, "bc": 2}))
eval = [void * 2 for void in [1, 2, 3] if void > 1]
print(eval)
do, debugger = 1, 2
print(do + debugger)

total = 0
for val in range(3):
    total += val
for object in [1, 2]:
    total += object
for type in {"a": 1}:
    total += len(type)
for given, match in {"a": 1}.items():
    total += len(given) + match
for lazy in range(3):
    lazy += 1
    total += lazy
for var in range(0, 4, 2):
    if var == 0:
        continue
    total += var
print(total, [then + 1 for then in [1]])
```

These loops run over a value that nothing else keeps.

```algodown
for number in Item(3, "kept", [7, 8]).parts():
    total += number
for key in Item(3, "kept", [7, 8]).table():
    total += len(key)
for amount in Item(3, "kept", [7, 8]).table().values():
    total += amount
print(total, [n + 1 for n in Item(3, "kept", [7, 8]).held], [c for c in Item(3, "kept", [7, 8]).new])
for number in Item(3, "kept", [7, 8]).held:
    total += number
print(total)
```

Nothing in this function's `try` can raise an error, so only its handler uses some of the variables.

```algodown
print(unhandled(1, 2))
```

Functions that a target's own library also has.

```algodown
print(hypot(3.0, 4.0), cbrt(27), write(1), die(1), include(1))
print(math([1, 2, 3], 2), mergesort({"a": 9, "bb": 4}), total_of([1, 2, 3]), sqrt(4.0))
```

Names that a target calls by itself, a list as a default, and capital names.

```algodown
note = Note()
other = Note("e", tags=["t"])
print(note.description, note.hash, note.constructor, note.tags, other.tags, note == Note(), note == other)
plain = Plain()
print(plain.constructor(), plain.initialize(), plain.new(5), plain.notify(), plain.finalize)
print(inspect(1), sys(2), scaled([1, 2, 3], 3))
for N in range(2):
    total = N
print(total)
```

## Output

```text
3 3 a
8 5
12
[4, 6]
3
17 [2]
65 [8, 9] ['k', 'e', 'p', 't']
80
2
7.0 27 2 3 4
13 16 18 2.0
d h c [] ['t'] True False
2 20 7 1 2
2 4 [6, 9, 3]
1
```
