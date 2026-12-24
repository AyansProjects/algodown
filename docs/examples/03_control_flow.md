---
project: control_flow
---

# Control flow

Choose advice from a weather forecast, grade a score, and search for the
first odd number whose square exceeds 50. Each condition must give a
true or false answer.

## Enum: Weather

- SUNNY
- RAINY
- SNOWY

## Functions

### advice

| input | type |
|---|---|
| forecast | Weather |

Gives text.

1. Depending on *forecast*:
   1. In case Weather.SUNNY:
      1. Return "sunglasses".
   2. In case Weather.RAINY:
      1. Return "umbrella".
   3. In case anything else:
      1. Return "boots".

### grade

| input | type |
|---|---|
| score | whole number |

Gives text.

1. If *score* ≥ 90, return "A".
2. Otherwise, if *score* ≥ 80:
   1. Return "B".
3. Otherwise, if *score* ≥ 70:
   1. Return "C".
4. Return "F".

## Main

1. For each *score* in [95, 83, 71, 40]:
   1. Print *score*, grade(*score*).
2. Let *n* be 0.
3. Let *found* be -1.
4. While *n* < 100:
   1. Increase *n* by 1.
   2. If *n* mod 2 = 0:
      1. Go on to the next *n*.
   3. If *n* × *n* > 50:
      1. Set *found* to *n*.
      2. Stop the loop.
5. Print "first odd number whose square passes 50:", *found*.
6. Print the list of *i* for each *i* from 10 down to 1 in steps of 3.
7. Let *vowels* be 0.
8. For each *letter* in "programming in markdown":
   1. If *letter* is in "aeiou":
      1. Increase *vowels* by 1.
9. Let *stock* be {"apples" ↦ 3, "pears" ↦ 0, "plums" ↦ 7}.
10. For each *fruit*, *quantity* in *stock*.items():
    1. If *quantity* = 0:
       1. Print *fruit*, "sold out".
11. Print "vowels:", *vowels*.
12. For each *weather* in [Weather.SUNNY, Weather.RAINY, Weather.SNOWY]:
    1. Print the *name* of *weather*, the *value* of *weather*, advice(*weather*).

## Output

Expected output

```text
95 A
83 B
71 C
40 F
first odd number whose square passes 50: 9
[10, 7, 4, 1]
pears sold out
vowels: 6
SUNNY 0 sunglasses
RAINY 1 umbrella
SNOWY 2 boots
```
