---
project: regressions
---

Cases that once printed differently in some language.

## Enum: Color

- RED
- GREEN

## Abstract class: Shape

```algodown
@abstract
def area(self) -> float: ...

def __str__(self) -> str:
    return "shape of area " + str(self.area())
```

## Class: Square extends Shape

| field | type  |
|-------|-------|
| side  | float |

```algodown
def area(self) -> float:
    return self.side * self.side
```

## Class: Bounded

A subclass must check its base class's field rules too.

| field | type | rule |
|-------|------|------|
| low   | int  | >= 0 |

## Class: Span extends Bounded

| field | type | rule |
|-------|------|------|
| high  | int  | >= 0 |

## Class: Account

| field | type | default |
|-------|------|---------|
| owner | str  |         |
| cents | int  | 0       |

```algodown
def deposit(self, n: int):
    self.cents += n
```

## Class: Savings extends Account

A subclass changing an inherited field in a loop must read the new value each time (Scala once read the
constructor's copy).

| field | type  | default |
|-------|-------|---------|
| rate  | float | 0.02    |

```algodown
def add_interest(self, months: int):
    for _ in range(months):
        self.cents = self.cents + int(self.cents * self.rate / 12)
```

## Class: Stock

Changing a field of an object read out of a dict or list (`stock[k].qty += 1`).

| field | type | default |
|-------|------|---------|
| sku   | str  |         |
| qty   | int  | 0       |

## Functions

```algodown
def norm(xs: list[float]) -> float:
    """Named like a Go runtime helper."""
    return sqrt(sum([x * x for x in xs]))

def bounds(n: int) -> int:
    return n + 1

def twice(f: Callable[[float], float], a: int, b: int) -> float:
    return 0.5 * (f(float(a)) + f(float(b)))

def spread(a: int, b: int, n: float) -> float:
    return (b - a) / n

def shout(s: str) -> str:
    s = s.upper()
    return s + "!"

def main() -> int:
    return 41

def run(x: int) -> int:
    return x + 1
```

## Main

```algodown
grid = [[1.0, 2.0], [3.0, 4.0]]
dup = copy(grid)
dup[0][0] = 99.0
print(grid, dup)
table = {"a": [1, 2]}
table2 = copy(table)
table2["a"].append(3)
print(table, table2)
print(norm([3.0, 4.0]), bounds(1))
print(twice(lambda x: x * x, 1, 3), spread(1, 4, 2.0), int(7.9 - 0.5))
print(shout("hi"))
print(main(), run(1))
zeros = [0.0 for _ in range(3)]
print(zeros)
last = -1
for i in range(4):
    last = i
print(last)
print(floor(2.5), ceil(2.1), floor(-2.5), sqrt(2.0))
c = Color.GREEN
print(c.name, c.value, Color.RED.value + 1)
print(Square(1.5))
for lo, hi in [(1, 2), (-1, 2), (1, -2)]:
    try:
        span = Span(lo, hi)
        print("ok", span.low, span.high)
    except Error as e:
        print(e.message)
bob = Savings("bob", 200000, 0.05)
bob.add_interest(3)
bob.deposit(1)
print(bob.owner, bob.cents)
stock = {"a": Stock("a", 1)}
stock["a"].qty += 4
stock["a"].qty = stock["a"].qty * 2
items = [Stock("b", 2)]
items[0].qty += 3
items[0].qty -= 1
print(stock["a"].qty, items[0].qty)
print(floor((7 - 1) / 3 + 1e-10) + 1, ceil(2 / 4 - 0.5) * 2)
# Text is compared by code point: "\r\n" is two of them, and so is "e" with a combining accent.
crlf = "a\r\nb\r\n"
print(crlf.split("\n"), crlf.split("\r"), crlf.count("\n"), crlf.find("\n"), "\n" in crlf, "\r" in crlf)
print(crlf.replace("\n", "|").split("|"), crlf.replace("\r", "").split("\n"))
print(crlf.startswith("a\r"), crlf.endswith("\n"), crlf.endswith("\r"))
accent = "e\u0301a"
print(accent.find("a"), "e" in accent, accent.count("e"), len(accent.replace("e", "")))
print(accent.startswith("e"), "e\u0301".endswith("\u0301"), len(accent.split("e")))
print("aaaa".count("aa"), "aaaa".replace("aa", "b"), "abc".find("z"), "x😀y".find("y"))
print("abc".find(""), "abc".startswith(""), "abc".endswith(""), "" in "abc", "a".startswith("ab"))
```
