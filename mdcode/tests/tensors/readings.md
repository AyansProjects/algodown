---
project: scaled_readings
---

# How far is each reading from zero?

Each mark on the dial is worth three units. First convert the signed
readings to units. Then find the distance from zero in marks. Display
the original readings twice to check that each calculation left them intact.

## Main

1. Let *marks* be the vector [-2.0, 0.0, 3.0].
2. Let *factor* be 3.0.
3. Print map each(*marks*, the function that maps *v* to *v* × *factor*).
4. Print map each(*marks*, the function that maps *v* to *v* if *v* ≥ 0.0, otherwise -*v*).
5. Print *marks* as text.
6. Print "Marks: {*marks*}".

## Output

```text
[-6.0, 0.0, 9.0]
[2.0, 0.0, 3.0]
[-2.0, 0.0, 3.0]
Marks: [-2.0, 0.0, 3.0]
```
