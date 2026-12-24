---
project: errors
---

# Errors

A function can stop with an error. The caller can handle it and keep going.
Here each age is checked separately, and a bad age in a group stops the
average calculation. The temperature example shows how the same handler
catches a broken field rule.

## Record: Temperature

| field | type | rule |
|---|---|---|
| celsius | number | >= -273.15 |

## Functions

### parse age

| input | type |
|---|---|
| text | text |

Gives a whole number.

1. Let *digits* be *text*.strip().
2. If *digits* = "", stop with the error "age is empty".
3. For each *digit* in *digits*:
   1. If *digit* is not in "0123456789", stop with the error "not a number: {*digits*}".
4. Let *age* be *digits* as a whole number.
5. If *age* > 150, stop with the error "unlikely age: {*age*}".
6. Return *age*.

### average age

| input | type |
|---|---|
| texts | list of text |

Gives a number.

1. Let *total* be 0.
2. For each *entry* in *texts*:
   1. Increase *total* by parse age(*entry*).
3. Return *total* / the length of *texts*.

## Main

1. For each *text* in ["42", " 7 ", "", "abc", "200"]:
   1. Try:
      1. Print "age", parse age(*text*).
   2. If that fails with error *e*:
      1. Print "rejected:", the *message* of *e*.
2. Try:
   1. Print average age(["30", "40", "x"]).
3. If that fails with error *e*:
   1. Print "average failed:", the *message* of *e*.
4. Try:
   1. Let *reading* be Temperature(-300.0).
   2. Print *reading*.
5. If that fails with error *e*:
   1. Print "bad temperature:", the *message* of *e*.
6. Print Temperature(21.5).

## Output

Expected output

```text
age 42
age 7
rejected: age is empty
rejected: not a number: abc
rejected: unlikely age: 200
average failed: not a number: x
bad temperature: Temperature: celsius must be >= -273.15
Temperature(celsius=21.5)
```
