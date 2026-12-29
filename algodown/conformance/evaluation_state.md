---
project: evaluation_state
---

A call changes what an operand before it has read. Operands are read from left to right, so the earlier one keeps the
value it had. `risky` can raise an error, which some targets check in a statement of its own.

## Class: Counter

| field | type | default |
|---|---|---|
| n | int | 1 |
| label | str | "a" |
| xs | list[int] | [] |

```algodown
def bump(self) -> int:
    self.n += 1
    self.label = self.label + "b"
    self.xs.append(self.n)
    return self.n

def risky(self, limit: int) -> int:
    if self.n > limit:
        raise Error("too many")
    self.n += 1
    return self.n

def inside(self) -> int:
    return self.n * 100 + self.bump()
```

## Functions

```algodown
def say(text: str) -> int:
    print(text)
    return len(text)

def take(limit: int) -> int:
    if limit < 0:
        raise Error("negative")
    print("take", limit)
    return limit

def pair(a: int, b: int) -> int:
    return a * 100 + b

```

## Main

```algodown
c = Counter()
print(c.n, c.bump())
print(c.label, c.bump())
print(pair(c.n, c.bump()))
print(c.n + c.bump(), c.n * 10 - c.bump())
print([c.n, c.bump()])
print(f"{c.n} {c.bump()} {c.label}")
print(c.n < c.bump(), c.label == str(c.bump()))
print(max(c.n, c.bump()), min(c.n, c.bump()))
print(c.inside())
print({c.n: c.bump()})
d = {"k": c.n + c.bump()}
print(d["k"], len(c.xs) * 100 + c.bump())
k = c.n
k += c.bump()
print(k)
c.n += c.bump()
print(c.n)
print(c.n, c.risky(100))
print(c.bump(), c.risky(100), c.n)
print(pair(c.n, c.risky(100)), c.n + c.risky(100), c.risky(100) + c.n)
print(say("first"), take(2), say("third"))
print(say("one") + take(3) * say("two"))
c.n += c.risky(100)
print(c.n)
ys = [5, 6, 7]
print(ys[0] + c.n, c.bump(), ys[c.n - c.n] + c.bump())
c.xs = [1, 2]
print(c.xs[0], len(c.xs), c.bump(), len(c.xs))
c.xs[0] += c.bump()
print(c.xs)
if c.n < c.risky(100) and c.n == c.n:
    print("less", c.n)
while c.n < c.bump() and c.n < 50:
    c.n += 9
print(c.n)
```
