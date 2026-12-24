---
project: scalar_stops
---

A program from the scalar generators stops at a division by zero with one
`error: ...` line and no stack trace. The host function selects those generators.

## Host Functions

```mdcode
def share(total: int, people: int) -> int:
    return total // people
```

## Main

```mdcode
print("before")
print(share(12, 4))
print(share(10, 0))
```
