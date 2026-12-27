---
project: range_loops
---

## Functions

`bound` prints when it runs, so the output shows that a range's bounds are
evaluated once, before the first step.

```algodown
def bound(tag: str, n: int) -> int:
    print(tag)
    return n

def countdown(n: int) -> int:
    total = 0
    for i in range(n, 0, -2):
        i = i * 10
        total += i
    return total
```

## Main

```algodown
total = 0
for i in range(5):
    i = i * 10
    total += i
print(total)
print(countdown(5))
n = 4
count = 0
for i in range(n):
    n = n - 1
    count += 1
print(count, n)
for i in range(bound("start", 1), bound("stop", 4), bound("step", 1)):
    print(i)
for i in range(6):
    if i % 2 == 0:
        i = 100
        continue
    print(i)
step = 3
seen = ""
for i in range(0, 10, step):
    step = 1
    i += 1
    seen = seen + str(i)
print(seen)
for i in range(3):
    for j in range(2):
        i = i + j
    print(i)
```
