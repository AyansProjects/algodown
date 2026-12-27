---
project: range_limits
---

## Functions

A range near the end of int64 stops where Python's does: the value after the
last one would not fit, and it is past the stop too. `steps` takes its step
at run time; a zero step stops the program with an error. A range that ends
at the smallest int going up, or at the largest going down, is empty unless
it starts past that end, which no int can.

```algodown
def steps(start: int, stop: int, step: int) -> str:
    seen = ""
    for i in range(start, stop, step):
        seen = seen + " " + str(i)
    return seen
```

## Main

```algodown
top = 9223372036854775807
low = -9223372036854775807 - 1
seen = ""
for i in range(top - 7, top, 3):
    seen = seen + " " + str(top - i)
print(seen)
seen = ""
for i in range(low + 7, low, -3):
    seen = seen + " " + str(i - low)
print(seen)
seen = ""
for i in range(top - 2, top):
    seen = seen + " " + str(top - i)
print(seen)
print(steps(top - 7, top, 3))
print(steps(low + 7, low, -3))
print(steps(low, top, top))
print(steps(top, low, low))
seen = ""
for i in range(low, low):
    seen = seen + " " + str(i)
for i in range(0, low):
    seen = seen + " " + str(i)
for i in range(low, low, 3):
    seen = seen + " " + str(i)
for i in range(top, top, -1):
    seen = seen + " " + str(i)
for i in range(0, top, -2):
    seen = seen + " " + str(i)
for i in range(5, 9223372036854775807, -1):
    seen = seen + " " + str(i)
print("[" + seen + steps(low, low, 1) + steps(top, top, -1) + "]")
print(steps(0, 5, 0))
```
