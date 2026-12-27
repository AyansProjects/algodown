---
project: evaluation_order
---

## Class: Trace

Each call adds its tag to `seen` and returns how many tags there are, so
the output shows the order of the calls.

| field | type | default |
|-------|------|---------|
| seen  | str  | ""      |

```algodown
def step(self, tag: str) -> int:
    self.seen = self.seen + tag
    return len(self.seen)
```

## Functions

```algodown
def pair(a: int, b: int) -> str:
    return f"{a},{b}"

def three(a: int, b: int, c: int) -> int:
    return a * 100 + b * 10 + c
```

## Main

```algodown
t = Trace()
print(t.step("a"), t.step("b"))
print(pair(t.step("c"), t.step("d")))
print(three(t.step("e"), t.step("f"), t.step("g")))
print(t.step("h") - t.step("i"))
print(t.step("j") * 100 + t.step("k") // 1)
print(float(t.step("l")) / float(t.step("m")))
print(t.step("n") < t.step("o"))
print([t.step("p"), t.step("q")])
print({t.step("r"): t.step("s")})
print(f"{t.step('t')}<{t.step('u')}")
print(str(t.step("v")) + str(t.step("w")))
print(max(t.step("x"), t.step("y")), min(t.step("z"), t.step("A")))
print(t.step(str(t.step("B"))))
print(t.seen)
```
