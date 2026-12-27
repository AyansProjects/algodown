---
project: edge_cases
---

## Enum: Level

- LOW
- MID = 5
- HIGH = 9

## Interface: Source[T]

```algodown
def next_value(self) -> T:
    ...
```

## Class: Counter[T] implements Source[T]

| field | type    | default |
|-------|---------|---------|
| items | list[T] | []      |
| n     | int     | 0       |

```algodown
def next_value(self) -> T:
    self.n += 1
    return self.items[self.n - 1]
```

## Class: Words[T] implements Source[T]

| field | type    |
|-------|---------|
| words | list[T] |

```algodown
def next_value(self) -> T:
    return self.words.pop(0)
```

## Record: Point

| field | type |
|-------|------|
| x     | int  |
| y     | int  |

```algodown
@static
def origin() -> Point:
    return Point(0, 0)
```

## Abstract class: Animal

| field | type |
|-------|------|
| name  | str  |

```algodown
@abstract
def sound(self) -> str:
    ...

def speak(self) -> str:
    return f"{self.name} says {self.sound()}"
```

## Class: Dog extends Animal

```algodown
def sound(self) -> str:
    return "woof"
```

## Class: Puppy extends Dog

| field | type | default |
|-------|------|---------|
| age   | int  | 1       | 

```algodown
def sound(self) -> str:
    return "yip" + "!" * self.age
```

## Constants

- GREETING: str = "hi ??! \"q\" \\ tab\tend"
- LIMITS: int = 3

## Functions

```algodown
def take[T](s: Source[T], n: int) -> list[T]:
    out: list[T] = []
    for i in range(n):
        out.append(s.next_value())
    return out

def first_high(levels: list[Level]) -> int:
    count = 0
    for lv in levels:
        match lv:
            case Level.HIGH:
                break
            case Level.MID:
                count += 10
            case _:
                count += 1
    return count

def risky(x: int) -> int:
    if x == 3:
        raise Error(f"bad {x}")
    return x * 2

def guarded(n: int) -> int:
    try:
        n = risky(n)
        n = risky(n + 1)
    except Error as e:
        print("caught", e.message, n)
    return n

def until_bad(xs: list[int]) -> int:
    total = 0
    for x in xs:
        if x > 100:
            break
        try:
            total += risky(x)
        except Error as e:
            total += 1000
            continue
    return total

def find(d: dict[str, int], k: str) -> int | None:
    if k in d:
        return d[k]
    return None

def label(p: Point | None) -> str:
    if p is None:
        return "nowhere"
    return f"at {p.x},{p.y}"
```

## Main

```algodown
c: Counter[int] = Counter([10, 20, 30, 40])
print(take(c, 3), take(Words(["a", "b", "c"]), 2), c.n)
print(first_high([Level.LOW, Level.MID, Level.HIGH, Level.LOW]), Level.MID)
print(guarded(1), guarded(3), guarded(2))
print(until_bad([1, 3, 5, 200, 7]))
d = {"a": 1, "b": 2}
print(find(d, "a"), find(d, "z"), d.get("z", -1), label(None), label(Point(1, -2)))
print(GREETING, len(GREETING), repr(GREETING))
s = "héllo wörld ünïcode"
print(s.upper(), len(s), s[1], s[-1], s[2:5], s.find("w"), s.split(" "))
print([1e16, 1e15, 0.1 + 0.2, -0.0, 1e-5, 0.0001, 123456789.125, 2.5e-300, round(2.675, 2), round(0.5), round(1.5)])
print(7 // -2, -7 % 3, 7.5 // 2.0, -7.5 % 2.0, 2 ** 10, 2.0 ** 0.5)
animals: list[Animal] = [Dog("rex"), Puppy("bit", 3)]
print([a.speak() for a in animals], Point.origin(), Point(1, 2) == Point(1, 2), Point(1, 2) == Point(2, 1))
levels = {Level.LOW: "low", Level.HIGH: "high"}
for k, v in levels.items():
    print(k, v)
names = set(["x", "y", "x"])
print(len(names), sorted(names), "x" in names, Level.MID in set([Level.MID]))
words = "the quick  brown\tfox".split()
print(words, "-".join(words), " pad ".strip() + "|", "a,b,,c".split(","), "abcabc".replace("b", "XY"), "abcabc".count("bc"))
m = {"k": [1, 2], "j": []}
m["j"].append(5)
extra = [3]
m["k"].extend(extra)
popped = m.pop("k")
print(m, popped, int("  -42 "), float("3.5e2"), str(3.0), str(True), [None, 1])
grid = [[i * j for j in range(3)] for i in range(3)]
k = 10
add_k: Callable[[int], int] = lambda v: v + k
print(grid, [add_k(v) for v in [1, 2]], sorted(["b", "a", "C"]), min("b", "a"), max(3, 9, 2), abs(-2.5))
```
