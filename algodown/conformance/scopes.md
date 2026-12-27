---
project: scopes
---

## Functions

```algodown
def f(xs: list[int]) -> int:
    total = 0
    for x in xs:
        y = x * 2
        if y > 2:
            z = y + 1
            total += z
    z = 100
    y = [x * 3 for x in xs]
    for v in y:
        try:
            w = v // (v - 7)
            if w > 3:
                raise Error("big")
            total += w
        except Error as e:
            total += 1
    w = 5
    e = "e"
    return total + z + w + len(e)
```

## Main

```algodown
d = {"a": 1}
for k, v in d.items():
    print(k, v)
k = 10
v = [k]
print(f([1, 2, 3]), k, v)
```
