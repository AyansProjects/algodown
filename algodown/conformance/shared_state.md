---
project: shared_state
---

Statements that read and change one object. An operand that is a list is the list itself, so a change made by a later
operand shows in it.

## Class: Box

| field | type | default |
|---|---|---|
| name | str | |
| n | int | |
| f | float | |
| xs | list[int] | |
| words | list[str] | |
| d | dict[str, int] | |
| next | Box \| None | None |

```algodown
def bump(self) -> int:
    self.n += 1
    return self.n

def put(self, k: str, v: int) -> int:
    self.d[k] = v
    return len(self.d)

def grow(self, v: int) -> int:
    self.xs.append(v)
    return len(self.xs)

def title(self) -> str:
    return self.name + "!"

def own(self) -> None:
    self.d[self.name] = self.n
    self.d[self.name] += self.n
    self.xs[self.n] = self.n
    self.xs[self.n] += self.xs[0]
    self.name += self.name
    self.xs += self.xs
    self.f *= self.f

def tour(self) -> int:
    for x in self.xs:
        self.n += x
    for x in self.xs:
        self.n += x + self.bump()
    for k in self.d.keys():
        self.n += self.d[k] + self.bump()
    for k, v in self.d.items():
        self.name += str(v)
        self.bump()
    for c in self.name:
        if c == "a":
            self.bump()
    while self.n < self.bump() and self.n < 300:
        self.n += 50
    if self.n > 0 and total(self.xs, self.grow(self.n)) > 0:
        self.n = 0
    return self.n if total(self.xs, self.bump()) > 0 else self.bump()
```

## Functions

```algodown
def total(xs: list[int], extra: int) -> int:
    return sum(xs) + extra

def both(a: str, b: str, k: int) -> str:
    return a + b + str(k)

def widen(b: Box) -> int:
    b.xs.append(9)
    return 1
```

## Main

```algodown
b = Box("ab", 1, 1.5, [1, 2, 3], ["p", "q", "r"], {"ab": 4})
b.d[b.name] = b.n
b.d[b.name] += b.n
b.d["ab"] += b.d[b.name]
b.xs[b.n] = b.n + 5
b.xs[b.n] += b.xs[b.n]
b.xs[b.xs[0]] -= 1
b.words[b.n] += b.name
b.words[b.n] = b.words[b.n] + b.title()
b.name += b.title()
b.name = b.name + b.name
b.f += b.f * b.n
b.f = b.f / b.f
print(b.name, b.n, b.f, b.xs, b.words, b.d)
b.own()
print(b.name, b.n, b.f, b.xs, b.words, b.d)
b.n = b.bump() + b.n
print(b.n, b.xs[0] + b.bump(), b.name)
print(b.put(b.title(), b.n), b.d)
print(b.grow(b.n), b.xs, b.grow(b.xs[0]))
print(total(b.xs, b.bump()), len(b.xs) + b.grow(1), b.xs)
print(both(b.name, b.words[0], b.bump()), both(b.title(), b.name, b.n))
print(b.xs[b.bump() - b.n], b.words[len(b.xs) - len(b.xs)] + str(b.bump()))
print(f"{b.name} {b.bump()} {b.xs} {b.n}")
b.xs = b.xs + [b.bump()]
b.xs += [b.bump(), b.n]
b.words[0] += str(b.bump())
b.words[0] = b.words[0] + str(b.bump()) + b.words[0]
print(b.xs, b.words)
for x in b.xs:
    b.n += x
print(b.n)
b.next = Box("cd", b.n, b.f, [b.n], [b.name], {b.name: b.bump()})
o = b.next
if o is not None:
    o.n = b.n - o.n
    b.n += o.bump()
    o.name += b.name
    b.d[o.name] = o.n
    o.xs[o.n - o.n] = b.xs[0] + o.bump()
    o.next = b
    print(o.n, b.n, o.name, len(b.d), o.xs)
    p = o.next
    if p is not None:
        p.n += p.n
        p.d[p.name] = p.n + b.n
        b.d[p.name] += p.d[b.name]
        p.name = b.name + p.name
        print(p.n, b.n, b.name, p.xs[0] + b.bump(), len(p.d))
print(total(b.xs, widen(b)), len(b.xs))
for w in b.words:
    b.name += w
for k in b.d.keys():
    b.n += b.d[k] + b.bump()
for k, v in b.d.items():
    b.f += v
    b.words.append(k)
print(b.tour(), b.n, b.f, b.xs, len(b.name), len(b.words))
```
