---
project: constants
---

## Constants

- `BASE: int = 2 ** 3`
- TOTAL: int = BASE + 2
- LABEL: str = "total"
- READY: bool = True

## Functions

```algodown
def scaled(n: int) -> int:
    product: int = n * TOTAL
    return product
```

## Main

```algodown
value: int = scaled(3)
print(LABEL, value, BASE, READY)
```
