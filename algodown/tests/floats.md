---
project: floats
---

## Constants

- FACTOR: float = 2

## Functions

```algodown
def ratio(value: float, by: float) -> float:
    return value / by

def describe(n: float) -> str:
    if n < 0:
        return "negative"
    elif n == 0:
        return "zero"
    else:
        return "positive"

def signed_zero(negative: bool) -> float:
    if negative:
        return -0.0
    return 0.0
```

## Main

```algodown
amount: float = 3
amount += 1
print(ratio(7, 2), 0.1 + 0.2, 1.0 / 3.0, 1e21, 2.5e-7)
print(1.0 // 0.1, -7.0 % 3, 7 % -3.0, -0.0, amount * FACTOR)
print(describe(-1.5), describe(0), describe(2))
print(f"{{amount}}={amount} text={describe(amount)} bool={amount > 0} count={len('π!')}")
print(f"{f'{1.5}'}")
print(abs(-3), abs(-3.5), min(4, 3.5, 5), max(1.0, 2, 1.5))
print(round(0.5), round(-0.5), round(1.5), round(-2.5), round(2.675, 2), round(0.125, 2), round(-0.001, 2))
print(str(7), str(True), str(2.0))
print(signed_zero(False), signed_zero(True))
print(1.0 / 16777216.0, 6.189700196426902e+26, f"{5.684341886080802e-14}", str(7.174648137343064e-43))
```
