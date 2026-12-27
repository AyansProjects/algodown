---
project: generic_calls_and_operators
---

Generic functions called with literals, `Mut` parameters that share a name with the caller's variable, and
an operator that can fail. Each once failed to compile in some language.

## Record: Money

| field    | type |
|----------|------|
| cents    | int  |
| currency | str  |

```algodown
def __add__(self, other: Money) -> Money:
    if other.currency != self.currency:
        raise Error("different currencies")
    return Money(self.cents + other.cents, self.currency)
```

## Class: Picker

| field | type |
|-------|------|
| label | str  |

```algodown
def pick[R](self, use_first: bool, a: R, b: R) -> R:
    if use_first:
        return a
    return b
```

## Functions

```algodown
def first[T](xs: list[T], fallback: T) -> T:
    if len(xs) == 0:
        return fallback
    return xs[0]

def add_bonus(scores: Mut[list[int]], bonus: int) -> None:
    for i in range(len(scores)):
        scores[i] = scores[i] + bonus

def total(xs: list[Money]) -> Money:
    acc = Money(0, "EUR")
    for x in xs:
        acc = acc + x
    return acc
```

## Main

```algodown
none: list[int] = []
print(first([7, 8], 0), first(none, 3), first([2.5], 0.0), first(["x"], "y"))
p = Picker("p")
print(p.pick(True, 1, 2), p.pick(False, "a", "b"))
scores = [1, 2]
add_bonus(scores, 5)
print(scores)
a = Money(150, "EUR") + Money(25, "EUR")
print(a.cents, a.currency)
print(total([Money(1, "EUR"), Money(2, "EUR"), a]).cents)
try:
    print((Money(1, "EUR") + Money(1, "USD")).cents)
except Error as e:
    print("error:", e.message)
```
